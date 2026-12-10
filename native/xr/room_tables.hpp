#pragma once

#include "viewer_room_table.hpp"

#include <openxr/openxr.h>

#include <array>
#include <chrono>
#include <optional>
#include <span>
#include <vector>

namespace dicomnav::xr {

inline constexpr std::array roomTableExtensions{
    XR_FB_SPATIAL_ENTITY_EXTENSION_NAME,
    XR_FB_SPATIAL_ENTITY_QUERY_EXTENSION_NAME,
    XR_FB_SPATIAL_ENTITY_STORAGE_EXTENSION_NAME,
    XR_FB_SPATIAL_ENTITY_CONTAINER_EXTENSION_NAME,
    XR_FB_SCENE_EXTENSION_NAME,
};

class RoomTables {
public:
    void initialize(XrInstance instance, XrSession session);
    bool available() const { return session_ != XR_NULL_HANDLE; }
    void start();
    void stop();
    void handleEvent(const XrEventDataBuffer& event);
    void update(XrSpace base, XrTime time, std::optional<Transform<LocalSpace, HeadSpace>> head);
    RoomTableStatus status() const { return status_; }
    std::span<const RoomTable> tables() const { return located_; }

private:
    enum class Stage { None, Rooms, Floors, LocateFloors, Members, DirectTables, Ready };
    struct Room {
        XrSpace layout;
        XrUuidEXT floorUuid;
        XrSpace floor = XR_NULL_HANDLE;
        std::vector<std::array<float, 2>> boundary;
    };
    struct Table {
        XrSpace space;
        RoomTableBounds bounds;
    };

    void clear(RoomTableStatus status);
    void startDirect();
    void report(const char* operation, std::optional<XrResult> result = std::nullopt) const;
    bool query(const XrSpaceFilterInfoBaseHeaderFB& filter);
    bool queryComponent(XrSpaceComponentTypeFB component);
    bool queryUuids(std::span<XrUuidEXT> uuids);
    bool queryNextMembers();
    bool receive(XrAsyncRequestIdFB request, bool keep);
    void complete();
    bool enableLocatable(XrSpace space) const;
    bool readBoundary(Room& room) const;
    std::optional<bool> hasTableLabel(XrSpace space) const;
    std::optional<std::size_t> currentRoom(XrSpace base, XrTime time,
        const Transform<LocalSpace, HeadSpace>& head) const;
    void loadMembers(std::size_t room);

    XrSession session_ = XR_NULL_HANDLE;
    PFN_xrQuerySpacesFB querySpaces_ = nullptr;
    PFN_xrRetrieveSpaceQueryResultsFB retrieveResults_ = nullptr;
    PFN_xrGetSpaceComponentStatusFB getStatus_ = nullptr;
    PFN_xrSetSpaceComponentStatusFB setStatus_ = nullptr;
    PFN_xrGetSpaceRoomLayoutFB getLayout_ = nullptr;
    PFN_xrGetSpaceContainerFB getContainer_ = nullptr;
    PFN_xrGetSpaceBoundary2DFB getBoundary_ = nullptr;
    PFN_xrGetSpaceSemanticLabelsFB getLabels_ = nullptr;
    PFN_xrGetSpaceBoundingBox2DFB getBounds_ = nullptr;

    Stage stage_ = Stage::None;
    RoomTableStatus status_ = RoomTableStatus::Unsupported;
    std::chrono::steady_clock::time_point deadline_;
    std::optional<XrAsyncRequestIdFB> request_;
    std::vector<XrAsyncRequestIdFB> discardedRequests_;
    std::vector<XrSpaceQueryResultFB> results_;
    std::vector<XrSpace> spaces_;
    std::vector<Room> rooms_;
    std::optional<std::size_t> selectedRoom_;
    std::vector<XrUuidEXT> members_;
    std::size_t memberCursor_ = 0;
    bool hasLocatedTable_ = false;
    std::vector<Table> tables_;
    std::vector<RoomTable> located_;
};

}  // namespace dicomnav::xr
