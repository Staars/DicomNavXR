#include "room_tables.hpp"

#include "scene.hpp"

#include <android/log.h>

#include <algorithm>
#include <cstring>
#include <string_view>
#include <utility>

namespace dicomnav::xr {
namespace {

constexpr auto requestTimeout = std::chrono::seconds{8};
constexpr uint32_t queryLimit = 100;
constexpr char logTag[] = "DicomNavXRScene";

template <typename Function>
bool loadFunction(XrInstance instance, const char* name, Function& function) {
    PFN_xrVoidFunction address = nullptr;
    if (XR_FAILED(xrGetInstanceProcAddr(instance, name, &address))) {
        return false;
    }
    function = reinterpret_cast<Function>(address);
    return function != nullptr;
}

bool sameUuid(const XrUuidEXT& a, const XrUuidEXT& b) {
    return std::memcmp(a.data, b.data, XR_UUID_SIZE_EXT) == 0;
}

bool uuidLess(const XrUuidEXT& a, const XrUuidEXT& b) {
    return std::memcmp(a.data, b.data, XR_UUID_SIZE_EXT) < 0;
}

bool validUuid(const XrUuidEXT& uuid) {
    return std::ranges::any_of(uuid.data, [](uint8_t byte) { return byte != 0; });
}

std::optional<Transform<LocalSpace, RoomTableSpace>> locateSurface(
    XrSpace space, XrSpace base, XrTime time) {
    constexpr XrSpaceLocationFlags required = XR_SPACE_LOCATION_POSITION_VALID_BIT |
        XR_SPACE_LOCATION_ORIENTATION_VALID_BIT | XR_SPACE_LOCATION_POSITION_TRACKED_BIT |
        XR_SPACE_LOCATION_ORIENTATION_TRACKED_BIT;
    XrSpaceLocation location{.type = XR_TYPE_SPACE_LOCATION};
    if (XR_FAILED(xrLocateSpace(space, base, time, &location)) ||
        (location.locationFlags & required) != required) {
        return std::nullopt;
    }
    const auto matrix = detail::matrixFromPose(location.pose);
    if (!std::ranges::all_of(matrix, [](float value) { return std::isfinite(value); }) ||
        matrix[9] <= 0.0f) {
        return std::nullopt;
    }
    return Transform<LocalSpace, RoomTableSpace>{matrix};
}

}  // namespace

void RoomTables::initialize(XrInstance instance, XrSession session) {
    if (loadFunction(instance, "xrQuerySpacesFB", querySpaces_) &&
        loadFunction(instance, "xrRetrieveSpaceQueryResultsFB", retrieveResults_) &&
        loadFunction(instance, "xrGetSpaceComponentStatusFB", getStatus_) &&
        loadFunction(instance, "xrSetSpaceComponentStatusFB", setStatus_) &&
        loadFunction(instance, "xrGetSpaceRoomLayoutFB", getLayout_) &&
        loadFunction(instance, "xrGetSpaceContainerFB", getContainer_) &&
        loadFunction(instance, "xrGetSpaceBoundary2DFB", getBoundary_) &&
        loadFunction(instance, "xrGetSpaceSemanticLabelsFB", getLabels_) &&
        loadFunction(instance, "xrGetSpaceBoundingBox2DFB", getBounds_)) {
        session_ = session;
        status_ = RoomTableStatus::Idle;
    }
}

void RoomTables::clear(RoomTableStatus status) {
    if (request_) {
        discardedRequests_.push_back(*request_);
        request_.reset();
    }
    for (const XrSpace space : spaces_) {
        xrDestroySpace(space);
    }
    spaces_.clear();
    results_.clear();
    rooms_.clear();
    selectedRoom_.reset();
    members_.clear();
    memberCursor_ = 0;
    hasLocatedTable_ = false;
    tables_.clear();
    located_.clear();
    stage_ = Stage::None;
    status_ = status;
}

void RoomTables::stop() {
    clear(available() ? RoomTableStatus::Idle : RoomTableStatus::Unsupported);
}

void RoomTables::report(const char* operation, std::optional<XrResult> result) const {
    constexpr std::array stages{"idle", "rooms", "floors", "locate-floors", "members", "direct-tables", "ready"};
    const auto stage = stages[static_cast<std::size_t>(stage_)];
    if (result) {
        __android_log_print(XR_FAILED(*result) ? ANDROID_LOG_WARN : ANDROID_LOG_INFO, logTag,
                            "stage=%s.%s result=%d", stage, operation, static_cast<int>(*result));
    } else {
        __android_log_print(ANDROID_LOG_WARN, logTag, "stage=%s.%s", stage, operation);
    }
}

void RoomTables::start() {
    stop();
    if (!available()) {
        return;
    }
    status_ = RoomTableStatus::Loading;
    stage_ = Stage::Rooms;
    if (!queryComponent(XR_SPACE_COMPONENT_TYPE_ROOM_LAYOUT_FB)) {
        startDirect();
    }
}

void RoomTables::startDirect() {
    clear(RoomTableStatus::Loading);
    stage_ = Stage::DirectTables;
    if (!queryComponent(XR_SPACE_COMPONENT_TYPE_BOUNDED_2D_FB)) {
        clear(RoomTableStatus::Failed);
    }
}

bool RoomTables::queryComponent(XrSpaceComponentTypeFB component) {
    const XrSpaceStorageLocationFilterInfoFB local{
        .type = XR_TYPE_SPACE_STORAGE_LOCATION_FILTER_INFO_FB,
        .location = XR_SPACE_STORAGE_LOCATION_LOCAL_FB,
    };
    const XrSpaceComponentFilterInfoFB filter{
        .type = XR_TYPE_SPACE_COMPONENT_FILTER_INFO_FB,
        .next = &local,
        .componentType = component,
    };
    return query(reinterpret_cast<const XrSpaceFilterInfoBaseHeaderFB&>(filter));
}

bool RoomTables::query(const XrSpaceFilterInfoBaseHeaderFB& filter) {
    // Match the native Quest sample's request sizing and timeout. The viewer watchdog
    // below limits how long the UI waits for a matching completion event.
    const XrSpaceQueryInfoFB queryInfo{
        .type = XR_TYPE_SPACE_QUERY_INFO_FB,
        .queryAction = XR_SPACE_QUERY_ACTION_LOAD_FB,
        .maxResultCount = queryLimit,
        .timeout = 0,
        .filter = &filter,
    };
    XrAsyncRequestIdFB request = 0;
    const auto result = querySpaces_(session_, reinterpret_cast<const XrSpaceQueryInfoBaseHeaderFB*>(&queryInfo),
                                     &request);
    report("submit", result);
    if (XR_FAILED(result)) {
        return false;
    }
    request_ = request;
    deadline_ = std::chrono::steady_clock::now() + requestTimeout;
    return true;
}

bool RoomTables::queryUuids(std::span<XrUuidEXT> uuids) {
    const XrSpaceStorageLocationFilterInfoFB local{
        .type = XR_TYPE_SPACE_STORAGE_LOCATION_FILTER_INFO_FB,
        .location = XR_SPACE_STORAGE_LOCATION_LOCAL_FB,
    };
    const XrSpaceUuidFilterInfoFB filter{
        .type = XR_TYPE_SPACE_UUID_FILTER_INFO_FB,
        .next = &local,
        .uuidCount = static_cast<uint32_t>(uuids.size()),
        .uuids = uuids.data(),
    };
    return query(reinterpret_cast<const XrSpaceFilterInfoBaseHeaderFB&>(filter));
}

bool RoomTables::queryNextMembers() {
    const std::size_t nextCount = std::min<std::size_t>(queryLimit, members_.size() - memberCursor_);
    const auto next = std::span{members_}.subspan(memberCursor_, nextCount);
    memberCursor_ += nextCount;
    return queryUuids(next);
}

void RoomTables::handleEvent(const XrEventDataBuffer& event) {
    if (!available()) {
        return;
    }
    if (event.type == XR_TYPE_EVENT_DATA_EVENTS_LOST && request_) {
        report("events-lost");
        clear(RoomTableStatus::Failed);
    } else if (event.type == XR_TYPE_EVENT_DATA_SPACE_QUERY_RESULTS_AVAILABLE_FB) {
        const auto id = reinterpret_cast<const XrEventDataSpaceQueryResultsAvailableFB&>(event).requestId;
        if (request_ == id && !receive(id, true)) {
            clear(RoomTableStatus::Failed);
        } else if (std::ranges::find(discardedRequests_, id) != discardedRequests_.end()) {
            receive(id, false);
        }
    } else if (event.type == XR_TYPE_EVENT_DATA_SPACE_QUERY_COMPLETE_FB) {
        const auto& completed = reinterpret_cast<const XrEventDataSpaceQueryCompleteFB&>(event);
        if (request_ == completed.requestId) {
            request_.reset();
            report("complete", completed.result);
            if (XR_FAILED(completed.result)) {
                if (stage_ == Stage::Rooms || stage_ == Stage::Floors || stage_ == Stage::Members) {
                    startDirect();
                } else {
                    clear(RoomTableStatus::Failed);
                }
            } else {
                complete();
            }
        } else {
            std::erase(discardedRequests_, completed.requestId);
        }
    }
}

bool RoomTables::receive(XrAsyncRequestIdFB request, bool keep) {
    XrSpaceQueryResultsFB output{.type = XR_TYPE_SPACE_QUERY_RESULTS_FB};
    auto result = retrieveResults_(session_, request, &output);
    if (XR_FAILED(result)) {
        report("result-capacity", result);
        return false;
    }
    if (output.resultCountOutput == 0) {
        return true;
    }
    std::vector<XrSpaceQueryResultFB> batch(output.resultCountOutput);
    output.resultCapacityInput = output.resultCountOutput;
    output.results = batch.data();
    result = retrieveResults_(session_, request, &output);
    if (XR_FAILED(result)) {
        report("results", result);
        return false;
    }
    batch.resize(output.resultCountOutput);
    for (const auto& entry : batch) {
        if (entry.space == XR_NULL_HANDLE || std::ranges::find(spaces_, entry.space) != spaces_.end()) {
            continue;
        }
        if (keep) {
            results_.push_back(entry);
            spaces_.push_back(entry.space);
        } else {
            xrDestroySpace(entry.space);
        }
    }
    return true;
}

bool RoomTables::enableLocatable(XrSpace space) const {
    XrSpaceComponentStatusFB status{.type = XR_TYPE_SPACE_COMPONENT_STATUS_FB};
    auto result = getStatus_(space, XR_SPACE_COMPONENT_TYPE_LOCATABLE_FB, &status);
    if (XR_FAILED(result)) {
        report("locatable-status", result);
        return false;
    }
    if (status.enabled || status.changePending) {
        return true;
    }
    const XrSpaceComponentStatusSetInfoFB info{
        .type = XR_TYPE_SPACE_COMPONENT_STATUS_SET_INFO_FB,
        .componentType = XR_SPACE_COMPONENT_TYPE_LOCATABLE_FB,
        .enabled = XR_TRUE,
        .timeout = 0,
    };
    XrAsyncRequestIdFB request = 0;
    result = setStatus_(space, &info, &request);
    if (XR_SUCCEEDED(result) || result == XR_ERROR_SPACE_COMPONENT_STATUS_ALREADY_SET_FB ||
        result == XR_ERROR_SPACE_COMPONENT_STATUS_PENDING_FB) {
        return true;
    }
    report("enable-locatable", result);
    return false;
}

bool RoomTables::readBoundary(Room& room) const {
    XrBoundary2DFB output{.type = XR_TYPE_BOUNDARY_2D_FB};
    if (XR_FAILED(getBoundary_(session_, room.floor, &output)) || output.vertexCountOutput < 3) {
        return false;
    }
    std::vector<XrVector2f> vertices(output.vertexCountOutput);
    output.vertexCapacityInput = output.vertexCountOutput;
    output.vertices = vertices.data();
    if (XR_FAILED(getBoundary_(session_, room.floor, &output)) || output.vertexCountOutput < 3) {
        return false;
    }
    vertices.resize(output.vertexCountOutput);
    double area = 0;
    for (std::size_t i = 0, prev = vertices.size() - 1; i < vertices.size(); prev = i++) {
        const auto [x, y] = vertices[i];
        if (!std::isfinite(x) || !std::isfinite(y)) {
            return false;
        }
        room.boundary.push_back({x, y});
        area += double{vertices[prev].x} * y - double{vertices[prev].y} * x;
    }
    return std::isfinite(area) && area != 0;
}

std::optional<bool> RoomTables::hasTableLabel(XrSpace space) const {
    const XrSemanticLabelsSupportInfoFB support{
        .type = XR_TYPE_SEMANTIC_LABELS_SUPPORT_INFO_FB,
        .flags = XR_SEMANTIC_LABELS_SUPPORT_MULTIPLE_SEMANTIC_LABELS_BIT_FB |
                 XR_SEMANTIC_LABELS_SUPPORT_ACCEPT_DESK_TO_TABLE_MIGRATION_BIT_FB,
        .recognizedLabels = "TABLE,OTHER",
    };
    XrSemanticLabelsFB output{.type = XR_TYPE_SEMANTIC_LABELS_FB, .next = &support};
    if (XR_FAILED(getLabels_(session_, space, &output)) || output.bufferCountOutput == 0) {
        return std::nullopt;
    }
    std::vector<char> buffer(output.bufferCountOutput);
    output.bufferCapacityInput = output.bufferCountOutput;
    output.buffer = buffer.data();
    if (XR_FAILED(getLabels_(session_, space, &output)) || output.bufferCountOutput > buffer.size()) {
        return std::nullopt;
    }
    std::string_view labels(buffer.data(), output.bufferCountOutput);
    labels = labels.substr(0, labels.find('\0'));
    while (!labels.empty()) {
        const auto comma = labels.find(',');
        if (labels.substr(0, comma) == "TABLE") {
            return true;
        }
        if (comma == std::string_view::npos) {
            break;
        }
        labels.remove_prefix(comma + 1);
    }
    return false;
}

void RoomTables::complete() {
    const auto batch = std::exchange(results_, {});
    if (stage_ == Stage::Rooms) {
        if (batch.empty() || batch.size() >= queryLimit) {
            startDirect();
            return;
        }
        std::vector<XrUuidEXT> floors;
        for (const auto& entry : batch) {
            XrRoomLayoutFB output{.type = XR_TYPE_ROOM_LAYOUT_FB};
            auto result = getLayout_(session_, entry.space, &output);
            if (XR_SUCCEEDED(result) && output.wallUuidCountOutput != 0) {
                std::vector<XrUuidEXT> walls(output.wallUuidCountOutput);
                output.wallUuidCapacityInput = output.wallUuidCountOutput;
                output.wallUuids = walls.data();
                result = getLayout_(session_, entry.space, &output);
            }
            if (XR_FAILED(result)) {
                report("layout", result);
                continue;
            }
            if (!validUuid(output.floorUuid)) {
                continue;
            }
            rooms_.push_back({entry.space, output.floorUuid});
            if (std::ranges::none_of(floors, [&](const auto& uuid) { return sameUuid(uuid, output.floorUuid); })) {
                floors.push_back(output.floorUuid);
            }
        }
        if (floors.empty()) {
            report("missing-floor");
            startDirect();
            return;
        }
        stage_ = Stage::Floors;
        if (!queryUuids(floors)) {
            startDirect();
        }
    } else if (stage_ == Stage::Floors) {
        for (auto& room : rooms_) {
            const auto entry = std::ranges::find_if(batch, [&](const auto& result) {
                return sameUuid(result.uuid, room.floorUuid);
            });
            if (entry == batch.end()) {
                continue;
            }
            room.floor = entry->space;
            if (!readBoundary(room) || !enableLocatable(room.floor)) {
                room.floor = XR_NULL_HANDLE;
            }
        }
        std::erase_if(rooms_, [](const Room& room) { return room.floor == XR_NULL_HANDLE; });
        if (rooms_.empty()) {
            startDirect();
            return;
        }
        stage_ = Stage::LocateFloors;
        deadline_ = std::chrono::steady_clock::now() + requestTimeout;
    } else if (stage_ == Stage::Members || stage_ == Stage::DirectTables) {
        const bool roomMembers = stage_ == Stage::Members;
        const auto initialTables = tables_.size();
        std::size_t inScope = 0, readableLabels = 0, tableLabels = 0, validBounds = 0;
        for (const auto& entry : batch) {
            if (roomMembers && !std::ranges::binary_search(members_, entry.uuid, uuidLess)) {
                continue;
            }
            ++inScope;
            const auto mappedTable = hasTableLabel(entry.space);
            readableLabels += mappedTable.has_value();
            if (!mappedTable.value_or(false)) {
                continue;
            }
            ++tableLabels;
            XrRect2Df rect{};
            if (XR_FAILED(getBounds_(session_, entry.space, &rect))) {
                continue;
            }
            const auto [x, y] = rect.offset;
            const RoomTableBounds bounds{{x, y}, {x + rect.extent.width, y + rect.extent.height}};
            if (!bounds.valid()) {
                continue;
            }
            ++validBounds;
            if (enableLocatable(entry.space)) {
                tables_.push_back({entry.space, bounds});
            }
        }
        __android_log_print(ANDROID_LOG_INFO, logTag,
                            "stage=%s.candidates results=%zu in-scope=%zu readable-labels=%zu "
                            "table-labels=%zu valid-bounds=%zu locatable=%zu",
                            roomMembers ? "members" : "direct-tables", batch.size(), inScope,
                            readableLabels, tableLabels, validBounds, tables_.size() - initialTables);
        if (memberCursor_ < members_.size()) {
            if (!queryNextMembers()) {
                startDirect();
            }
        } else if (tables_.empty()) {
            if (roomMembers) {
                startDirect();
            } else {
                clear(RoomTableStatus::NoTables);
            }
        } else {
            members_.clear();
            stage_ = Stage::Ready;
            status_ = RoomTableStatus::Ready;
            deadline_ = std::chrono::steady_clock::now() + requestTimeout;
        }
    }
}

std::optional<std::size_t> RoomTables::currentRoom(XrSpace base, XrTime time,
        const Transform<LocalSpace, HeadSpace>& head) const {
    std::optional<std::size_t> found;
    for (std::size_t i = 0; i < rooms_.size(); ++i) {
        const auto surface = locateSurface(rooms_[i].floor, base, time);
        if (!surface) {
            continue;
        }
        const auto point = multiply(inverseRigid(*surface), head).matrix;
        if (point[14] > 0.0f && roomFloorContains(rooms_[i].boundary, point[12], point[13])) {
            if (found) {
                return std::nullopt;
            }
            found = i;
        }
    }
    return found;
}

void RoomTables::loadMembers(std::size_t room) {
    selectedRoom_ = room;
    const auto layout = rooms_[room].layout;
    XrSpaceComponentStatusFB component{.type = XR_TYPE_SPACE_COMPONENT_STATUS_FB};
    auto result = getStatus_(layout, XR_SPACE_COMPONENT_TYPE_SPACE_CONTAINER_FB, &component);
    if (XR_FAILED(result) || !component.enabled) {
        report("container-status", result);
        startDirect();
        return;
    }
    XrSpaceContainerFB output{.type = XR_TYPE_SPACE_CONTAINER_FB};
    result = getContainer_(session_, layout, &output);
    if (XR_FAILED(result)) {
        report("container-capacity", result);
        startDirect();
        return;
    }
    if (output.uuidCountOutput == 0) {
        report("container-empty");
        startDirect();
        return;
    }
    members_.resize(output.uuidCountOutput);
    output.uuidCapacityInput = output.uuidCountOutput;
    output.uuids = members_.data();
    result = getContainer_(session_, layout, &output);
    if (XR_FAILED(result)) {
        report("container", result);
        startDirect();
        return;
    }
    members_.resize(output.uuidCountOutput);
    std::erase_if(members_, [](const auto& uuid) { return !validUuid(uuid); });
    if (members_.empty()) {
        report("container-empty");
        startDirect();
        return;
    }
    std::ranges::sort(members_, uuidLess);
    members_.erase(std::unique(members_.begin(), members_.end(), sameUuid), members_.end());
    stage_ = Stage::Members;
    if (!queryNextMembers()) {
        startDirect();
    }
}

void RoomTables::update(XrSpace base, XrTime time, std::optional<Transform<LocalSpace, HeadSpace>> head) {
    located_.clear();
    const auto now = std::chrono::steady_clock::now();
    if (request_ && now >= deadline_) {
        report("watchdog", XR_TIMEOUT_EXPIRED);
        clear(RoomTableStatus::Failed);
    } else if (stage_ == Stage::LocateFloors) {
        if (const auto room = head ? currentRoom(base, time, *head) : std::nullopt) {
            loadMembers(*room);
        } else if (now >= deadline_) {
            report("watchdog", XR_TIMEOUT_EXPIRED);
            startDirect();
        }
    } else if (stage_ == Stage::Ready) {
        if (!head || (selectedRoom_ && currentRoom(base, time, *head) != selectedRoom_)) {
            status_ = RoomTableStatus::RoomUnclear;
            return;
        }
        for (std::size_t i = 0; i < tables_.size(); ++i) {
            const auto& table = tables_[i];
            if (const auto surface = locateSurface(table.space, base, time)) {
                located_.push_back({i, *surface, table.bounds});
            }
        }
        hasLocatedTable_ |= !located_.empty();
        if (selectedRoom_ && !hasLocatedTable_ && now >= deadline_) {
            report("members-untracked");
            startDirect();
        } else {
            status_ = located_.empty() ? RoomTableStatus::TableUntracked : RoomTableStatus::Ready;
        }
    }
}

}  // namespace dicomnav::xr
