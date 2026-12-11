#pragma once

#include "dicom_series.hpp"
#include "hybrid_envelope.hpp"
#include "mesh_lod.hpp"
#include "mesh_ply.hpp"
#include "transform.hpp"
#include "viewer_direction.hpp"
#include "viewer_hands.hpp"
#include "viewer_room_table.hpp"
#include "viewer_table.hpp"
#include "viewer_voi.hpp"
#include "xr_checks.hpp"

#include <android/asset_manager.h>

#include <array>
#include <cstddef>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace dicomnav::xr {

inline constexpr std::size_t eyeCount = 2;

struct DrawCpuTiming {
    double recordMs = 0;
    double submitWaitMs = 0;
    double fenceWaitMs = 0;
};

enum class DrawContent { Scene, VolumeIdle, Volume, MeshIdle, Mesh };

struct DrawWorkload {
    DrawContent content;
    std::optional<std::size_t> meshLod;

    bool operator==(const DrawWorkload&) const = default;
};

struct StereoDrawTiming {
    std::array<std::optional<double>, eyeCount> eyeGpuMs;
    // Both eyes share a queue and their GPU work can overlap.
    std::optional<double> frameGpuMs;
    std::optional<DrawWorkload> workload;
};

enum class DicomImportStatus;
enum class SceneMode { DicomViewer, DicomDisabled, StereoTest, OffscreenBenchmark };
enum class ViewerMode { Volume, Mesh };
enum class MeshViewStatus { Empty, Active, Invalid, UploadFailed, StorageFailed };
enum class RoomTableRequest { None, Start, Stop };

struct ViewerHandRequests {
    bool openPicker = false;
    bool togglePassthrough = false;
};

struct VolumeRenderOptions {
    bool transfer = false;
    bool hybrid = false;
    bool allowCtPackages = false;
    bool meshBenchmark = false;
    std::optional<float> clipOffsetMetres;
    float tableClearanceMetres = defaultTableClearanceMm / millimetresPerMetre;
    MeshLodMode meshLodMode = MeshLodMode::Full;
};

class VulkanRenderer {
public:
    VulkanRenderer() = default;
    ~VulkanRenderer();
    VulkanRenderer(const VulkanRenderer&) = delete;
    VulkanRenderer& operator=(const VulkanRenderer&) = delete;

    void createDevice(XrInstance instance, XrSystemId system);
    XrGraphicsBindingVulkan2KHR graphicsBinding() const;
    bool supportsColorFormat(VkFormat format, bool requireBlend) const;
    void createScene(VkFormat colorFormat, AAssetManager* assets, SceneMode mode,
                     VolumeRenderOptions options, bool measureGpu);
    void setDicomVolume(const dicomnav::DicomVolume& volume, const std::function<void(int)>& reportProgress,
                        const std::optional<TissueBounds>& tissueBounds = std::nullopt, bool trialRoi = false,
                        const std::optional<HybridEnvelope>& envelope = std::nullopt,
                        const std::function<void()>& commit = {},
                        const MeshInspectionGeometry* pairedMesh = nullptr, bool roomPhantom = false,
                        std::optional<bool> speedMode = std::nullopt);
    bool hasVolume() const { return static_cast<bool>(volume_); }
    bool hasMesh() const { return static_cast<bool>(mesh_); }
    bool hasLinkedMesh() const { return hasPair(); }
    bool showingMesh() const { return viewerMode_ == ViewerMode::Mesh; }
    void setViewerMode(ViewerMode mode);
    std::optional<ViewerMode> takeViewerModeRequest() { return std::exchange(viewerModeRequest_, std::nullopt); }
    void setDicomImportStatus(DicomImportStatus status, int progressPercent = -1, bool speedTransition = false);
    void setSpeedAvailable(bool available) { speedAvailable_ = available; }
    bool speedModeEnabled() const { return speedModeEnabled_; }
    bool takeSpeedModeRequest() { return std::exchange(speedModeRequested_, false); }
    void setPairedMeshProfile(const MeshInspectionGeometry& mesh, const DicomSeriesGeometry& geometry, bool faster);
    void setMesh(const MeshInspectionGeometry& mesh, const std::function<void()>& commit);
    void setMeshViewStatus(MeshViewStatus status);
    void toggleViewerHud() {
        auto& visible = showingMesh() ? meshHudVisible_ : volumeHudVisible_;
        visible = !visible;
    }
    bool locateViewerTable(const XrPosef& headInLocalSpace);
    void adjustViewerPose(const XrPosef& headInLocalSpace, ViewerTableInput input, ViewerControllerInputs controllers,
                          bool cycleVessels, bool resetPlacement, std::chrono::duration<float> framePeriod);
    ViewerHandRequests adjustViewerHands(const XrPosef& headInLocalSpace, const ViewerHandInputs& hands,
                                         bool pickerAvailable, std::chrono::nanoseconds displayTime);
    void setViewerHandControls(bool enabled) { viewerHandControls_ = enabled; }
    void cancelViewerInteraction();
    void changeViewerLocalSpace(std::optional<XrPosef> localInPreviousSpace);
    void updateViewerPresentation(const std::array<XrView, eyeCount>& viewsInLocalSpace,
                                  const XrPosef& headInLocalSpace);
    bool roomTableEligible() const;
    void setRoomTables(RoomTableStatus status, std::span<const RoomTable> tables);
    RoomTableRequest takeRoomTableRequest() { return std::exchange(roomTableRequest_, RoomTableRequest::None); }
    bool takeViewerQuitRequest() { return std::exchange(viewerQuitRequested_, false); }
    void createEye(std::size_t eye, VkExtent2D extent,
                   const std::vector<XrSwapchainImageVulkan2KHR>& images);
    std::optional<double> draw(std::size_t eye, uint32_t imageIndex, const XrView& viewInLocalSpace,
                               const XrPosef& headInLocalSpace, bool passthrough, DrawCpuTiming* cpuTiming = nullptr);
    StereoDrawTiming drawStereo(const std::array<uint32_t, eyeCount>& imageIndices,
                                const std::array<XrView, eyeCount>& viewsInLocalSpace,
                                const XrPosef& headInLocalSpace, bool passthrough, DrawCpuTiming* cpuTiming = nullptr);
    void destroyEyeTargets() noexcept;

private:
    friend class OffscreenCtBenchmark;

    using ShaderReader = std::function<std::vector<uint32_t>(const char*)>;

    struct Target {
        VkImageView color = VK_NULL_HANDLE;
        VkFramebuffer framebuffer = VK_NULL_HANDLE;
    };

    struct Eye {
        VkExtent2D extent{};
        VkImage depth = VK_NULL_HANDLE;
        VkDeviceMemory depthMemory = VK_NULL_HANDLE;
        VkImageView depthView = VK_NULL_HANDLE;
        std::vector<Target> targets;
    };

    struct VolumeTexture {
        VkImage image = VK_NULL_HANDLE;
        VkDeviceMemory memory = VK_NULL_HANDLE;
        VkImageView view = VK_NULL_HANDLE;
    };

    // Both models use a centered raster for viewer hit testing. Mesh vertices are
    // converted from patient LPS millimetres before entering this XR metre space.
    struct ViewerModel {
        TableDraw table;
        Transform<LocalSpace, VolumeSpace> localFromVolume;
        Transform<VolumeSpace, LocalSpace> volumeFromLocal;
        std::array<float, 4> extentMetres{};
    };

    struct ViewerPlacement {
        std::optional<Transform<LocalSpace, TableSpace>> localFromTable;
        ViewerRotation rotation = viewerDefaultRotation;
        float zoom = viewerDefaultZoom;
        bool placedOnPhysicalTable = false;
    };

    struct RoomTableSelection {
        std::size_t id;
        std::array<RoomTablePreview, 2> orientations;
        bool reversed = false;
        bool confirmed = false;
    };

    struct RoomTableVisual {
        RoomTable table;
        RoomTablePreview preview;
    };

    enum class RoomFeedback {
        Loading, Permission, PermissionDenied, NoRoom, RoomUnclear, NoTables, Failed,
        AimAtTable, PickTable, Confirm, Overhang, TrackingLost, Passthrough, Count
    };

    struct Volume : ViewerModel {
        explicit Volume(VkDevice device) : device(device) {}
        ~Volume();
        Volume(const Volume&) = delete;
        Volume& operator=(const Volume&) = delete;

        VkDevice device;
        VolumeTexture voxels;
        VolumeTexture bricks;
        VkBuffer uniformBuffer = VK_NULL_HANDLE;
        VkDeviceMemory uniformMemory = VK_NULL_HANDLE;
        std::string gridLabel;
        std::optional<ViewerVoi> voi;
        std::vector<std::array<float, 3>> envelopeVertices;
        std::optional<HybridEnvelopeSurface> envelopeSurface;
        std::optional<RoomTableFootprint> roomFootprint;
        float roomSupportY = 0.0f;
        bool roomPhantom = false;
    };

    struct VesselPreset {
        std::uint16_t lowHu;
        std::uint16_t highHu;
        bool shaded;
    };

    static constexpr std::array<VesselPreset, 5> viewerVesselPresets{{
        {0, 0, false}, {120, 500, false}, {180, 650, false}, {250, 1200, false}, {300, 0, true},
    }};

    // std140 offsets shared with phantom.frag.
    struct VolumeUniform {
        TableDraw table;
        std::array<float, 4> huConversion;
        std::array<std::int32_t, 4> displayLimits;
        std::array<std::array<std::int32_t, 4>, viewerVesselPresets.size()> vesselPresets;
    };
    static_assert(offsetof(VolumeUniform, huConversion) == 96 && offsetof(VolumeUniform, displayLimits) == 112 &&
                  offsetof(VolumeUniform, vesselPresets) == 128 && sizeof(VolumeUniform) == 208);

    struct Geometry {
        explicit Geometry(VkDevice device) : device(device) {}
        ~Geometry();
        Geometry(const Geometry&) = delete;
        Geometry& operator=(const Geometry&) = delete;

        VkDevice device;
        VkBuffer buffer = VK_NULL_HANDLE;
        VkDeviceMemory memory = VK_NULL_HANDLE;
        uint32_t sceneVertices = 0;
        uint32_t statusVertices = 0;
        uint32_t directionVertices = 0;
        uint32_t envelopeVertices = 0;
        uint32_t frameVertices = 0;

        struct Range {
            uint32_t first = 0;
            uint32_t count = 0;
        };
        std::array<std::array<Range, 4>, viewerButtons.size()> buttons;
        std::array<std::array<Range, 4>, viewerWristButtons.size()> wristButtons;
        std::array<Range, 2> controllerResetButtons;
        std::array<Range, 2> aimBeams;
        std::array<std::array<Range, viewerVesselPresets.size()>, 2> vesselLabels;
        std::array<Range, viewerVesselPresets.size()> wristVesselLabels;
        std::array<Range, 16> zoomLabels;
        std::array<Range, static_cast<std::size_t>(RoomFeedback::Count)> roomStatus;
        std::array<Range, 3> roomOutlines;
        Range roomHeadMarker;
        Range handStatus;
        Range aimPoint;
    };

    struct Mesh : ViewerModel {
        explicit Mesh(VkDevice device) : device(device) {}
        ~Mesh();
        Mesh(const Mesh&) = delete;
        Mesh& operator=(const Mesh&) = delete;

        VkDevice device;
        VkBuffer buffer = VK_NULL_HANDLE;
        VkDeviceMemory memory = VK_NULL_HANDLE;
        VkDeviceSize indexOffset = 0;
        std::array<MeshLodRange, meshLodCount> lods{};
        std::size_t activeLod = 0;
        std::optional<std::size_t> reportedLod;
        std::optional<Transform<VolumeSpace, VolumeSpace>> volumeFromMesh;
    };

    enum class PipelineKind { Geometry, Volume, Vessels, ShadedVessels, Envelope, Mesh };

    struct ViewerAim {
        Transform<LocalSpace, ViewerAimSpace> localFromAim;
        std::optional<ViewerButtonHit> button;
        std::optional<float> handHitDistance;
    };

    ViewerHud viewerHud() const;
    ViewerModel* viewerModel();
    const ViewerModel* viewerModel() const;
    ViewerPlacement& viewerPlacement();
    const ViewerPlacement& viewerPlacement() const;
    ViewerVoi* activeVoi();
    bool hasPair() const { return volume_ && mesh_ && mesh_->volumeFromMesh; }
    bool viewerHudVisible() const { return showingMesh() ? meshHudVisible_ : volumeHudVisible_; }
    bool applyViewerButton(ViewerButton button, const Transform<LocalSpace, HeadSpace>& head);
    void leaveRoomTable(bool keepPlacement = false);
    void refreshRoomTable();
    void showRoomTable(const RoomTable& table, RoomTablePreview preview);
    std::optional<RoomFeedback> roomFeedback() const;
    void drawRoomTable(const Geometry& geometry, const Transform<ClipSpace, LocalSpace>& clipFromLocal);

    void selectGraphicsQueue(const VkPhysicalDeviceProperties& deviceProperties);
    void createCommandResources();
    void createScene(VkFormat colorFormat, const ShaderReader& readShader, SceneMode mode,
                     VolumeRenderOptions options, bool measureGpu);
    void createRenderPass();
    void createPipeline(const ShaderReader& readShader);
    VkPipeline createGraphicsPipeline(const ShaderReader& readShader, VkPipelineLayout layout,
                                      PipelineKind kind, bool vesselBrickSkipping = true);
    std::unique_ptr<Geometry> createGeometry(const Volume* volume, DicomImportStatus status,
                                             int progressPercent = -1, std::optional<MeshViewStatus> meshStatus = {},
                                             bool speedTransition = false);
    bool viewerImportBlockingControls() const;
    std::unique_ptr<Mesh> prepareMesh(const MeshInspectionGeometry& source);
    void* mapGeometryBuffer(VkDeviceSize size, VkBufferUsageFlags usage,
                            VkBuffer& buffer, VkDeviceMemory& memory);
    DrawWorkload drawMesh(const Transform<ClipSpace, LocalSpace>& clipFromLocal);
    void createVolumeTextures(Volume& volume, dicomnav::Extent3u dimensions);
    void createVolumeTexture(Volume& volume, VkExtent3D extent, VkDeviceSize maxResourceSize,
                             bool bricks);
    void uploadVolume(Volume& volume, dicomnav::Extent3u dimensions,
                      std::span<const int16_t> voxels, const VolumeUniform& uniform,
                      const std::function<void(int)>& reportProgress);
    void createVolumeDescriptors();
    VolumeUniform createVolumeUniform(Volume& volume, dicomnav::DicomHuTransform huTransform);
    void writeVolumeDescriptors(const Volume& volume);
    void updateViewerModelPose(ViewerModel& model, const ViewerPlacement& placement) const;
    void resetViewerPlacement(const Transform<LocalSpace, HeadSpace>& head);
    struct DrawView {
        std::size_t eye;
        uint32_t imageIndex;
        const XrView& viewInLocalSpace;
    };
    void updateMeshLod(std::span<const DrawView> views, bool reportSelection);
    StereoDrawTiming drawViews(std::span<const DrawView> views, const XrPosef& headInLocalSpace,
                               bool passthrough, DrawCpuTiming* cpuTiming);
    DrawWorkload recordEye(const DrawView& view, const XrPosef& headInLocalSpace, bool passthrough,
                           uint32_t firstQuery);
    void beginCommands();
    void submitCommands(DrawCpuTiming* cpuTiming = nullptr);
    VkImageView createImageView(VkImage image, VkFormat format, VkImageAspectFlags aspect,
                                VkImageViewType type = VK_IMAGE_VIEW_TYPE_2D) const;
    uint32_t memoryType(uint32_t compatible, VkMemoryPropertyFlags required) const;

    VkInstance instance_ = VK_NULL_HANDLE;
    VkPhysicalDevice physicalDevice_ = VK_NULL_HANDLE;
    VkDevice device_ = VK_NULL_HANDLE;
    VkQueue queue_ = VK_NULL_HANDLE;
    uint32_t queueFamily_ = 0;
    VkCommandPool commandPool_ = VK_NULL_HANDLE;
    VkCommandBuffer commands_ = VK_NULL_HANDLE;
    VkFence renderFinished_ = VK_NULL_HANDLE;
    VkQueryPool timestampQueries_ = VK_NULL_HANDLE;
    uint32_t timestampBits_ = 0;
    double timestampPeriodNs_ = 0;
    VkFormat colorFormat_ = VK_FORMAT_UNDEFINED;
    VkFormat depthFormat_ = VK_FORMAT_UNDEFINED;
    VkRenderPass renderPass_ = VK_NULL_HANDLE;
    VkPipelineLayout pipelineLayout_ = VK_NULL_HANDLE;
    VkPipeline pipeline_ = VK_NULL_HANDLE;
    VkPipelineLayout meshPipelineLayout_ = VK_NULL_HANDLE;
    VkPipeline meshPipeline_ = VK_NULL_HANDLE;
    VkPipelineLayout volumePipelineLayout_ = VK_NULL_HANDLE;
    VkPipeline volumePipeline_ = VK_NULL_HANDLE;
    VkPipeline vesselPipeline_ = VK_NULL_HANDLE;
    VkPipeline shadedVesselPipeline_ = VK_NULL_HANDLE;
    VkPipeline envelopePipeline_ = VK_NULL_HANDLE;
    std::unique_ptr<Volume> volume_;
    std::unique_ptr<Mesh> mesh_;
    std::unique_ptr<Geometry> meshGeometry_;
    ViewerMode viewerMode_ = ViewerMode::Volume;
    std::optional<ViewerMode> viewerModeRequest_;
    bool speedAvailable_ = false;
    bool speedModeEnabled_ = false;
    bool speedModeRequested_ = false;
    bool speedTransition_ = false;
    MeshViewStatus meshViewStatus_ = MeshViewStatus::Empty;
    ViewerPlacement volumePlacement_;
    ViewerPlacement meshPlacement_;
    RoomTableStatus roomTableStatus_ = RoomTableStatus::Unsupported;
    RoomTableRequest roomTableRequest_ = RoomTableRequest::None;
    bool viewerQuitRequested_ = false;
    std::vector<RoomTable> roomTables_;
    std::optional<ViewerPlacement> placementBeforeRoom_;
    std::optional<RoomTableSelection> roomTableSelection_;
    std::optional<RoomTableVisual> roomTableVisual_;
    VkSampler volumeSampler_ = VK_NULL_HANDLE;
    VkDescriptorSetLayout volumeSetLayout_ = VK_NULL_HANDLE;
    VkDescriptorPool volumeDescriptorPool_ = VK_NULL_HANDLE;
    VkDescriptorSet volumeDescriptor_ = VK_NULL_HANDLE;
    SceneMode sceneMode_ = SceneMode::DicomDisabled;
    VolumeRenderOptions volumeOptions_;
    ViewerVolumeGrab viewerVolumeGrab_;
    ViewerHandInteraction viewerHandInteraction_;
    ViewerHandMenuGesture viewerHandMenuGesture_;
    ViewerWristMenuGesture viewerWristMenuGesture_;
    std::optional<Transform<LocalSpace, WristMenuSpace>> localFromWristMenu_;
    std::array<ViewerButtonTrigger, 2> viewerButtonTriggers_;
    std::array<std::optional<ViewerAim>, 2> viewerAims_;
    std::size_t viewerVesselPreset_ = 0;
    bool meshHudVisible_ = true;
    bool volumeHudVisible_ = true;
    bool viewerHandControls_ = false;
    bool viewerPickerAvailable_ = false;
    bool viewerHandMenuVisible_ = false;
    bool viewerSkinEnabled_ = true;
    float viewerSkinVisibility_ = 0.0f;
    ViewerVoiGrab viewerVoiGrab_;
    VoiFrameStyle voiFrameStyle_ = VoiFrameStyle::Idle;
    std::optional<Transform<HeadSpace, DirectionArrowSpace>> headFromDirectionArrow_;
    DicomImportStatus dicomImportStatus_{};
    int dicomProgressPercent_ = -1;
    std::unique_ptr<Geometry> geometry_;
    std::array<Eye, eyeCount> eyes_;
};

}  // namespace dicomnav::xr
