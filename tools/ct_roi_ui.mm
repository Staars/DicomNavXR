#import <AppKit/AppKit.h>
#import <CoreGraphics/CoreGraphics.h>

#include "ct_roi_support.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

namespace {

using Index = std::array<std::uint32_t, 3>;
using Spacing = std::array<double, 3>;
using dicomnav::roi::VoxelBox;

struct Plane {
    std::size_t horizontal;
    std::size_t vertical;
    std::size_t normal;
    bool reverseVertical;
};

constexpr std::array planes{
    Plane{0, 1, 2, false},  // Axial source image
    Plane{0, 2, 1, true},   // Coronal, increasing slice position up
    Plane{1, 2, 0, true},   // Sagittal, increasing slice position up
};
constexpr char axes[] = "XYZ";

struct Selection {
    Index first{};
    Index last{};  // Inclusive voxel indices

    bool valid(Index dimensions) const {
        for (std::size_t axis = 0; axis < dimensions.size(); ++axis) {
            if (first[axis] > last[axis] || last[axis] >= dimensions[axis]) {
                return false;
            }
        }
        return last[2] > first[2];
    }

    VoxelBox box() const {
        return {{first[0], first[1], first[2]},
                {last[0] - first[0] + 1, last[1] - first[1] + 1, last[2] - first[2] + 1}};
    }
};

Index volumeDimensions(const dicomnav::DicomVolume& volume) {
    const auto [x, y, z] = volume.geometry.dimensions;
    return {x, y, z};
}

Spacing volumeSpacing(const dicomnav::DicomVolume& volume) {
    const auto [x, y, z] = volume.geometry.spacing;
    return {x, y, z};
}

NSImage* sliceImage(const dicomnav::DicomVolume& volume, Plane plane, std::uint32_t slice,
                    double level, double windowWidth) {
    const auto dimensions = volumeDimensions(volume);
    const auto width = dimensions[plane.horizontal];
    const auto height = dimensions[plane.vertical];
    const double low = level - windowWidth * 0.5;
    const double scale = 255 / windowWidth;
    std::vector<std::uint8_t> pixels(static_cast<std::size_t>(width) * height);
    Index index{};
    index[plane.normal] = slice;
    for (std::uint32_t row = 0; row < height; ++row) {
        index[plane.vertical] = plane.reverseVertical ? height - row - 1 : row;
        for (std::uint32_t column = 0; column < width; ++column) {
            index[plane.horizontal] = column;
            const auto source = (static_cast<std::size_t>(index[2]) * dimensions[1] + index[1]) *
                                dimensions[0] + index[0];
            const auto gray = std::clamp((volume.hu[source] - low) * scale, 0.0, 255.0);
            pixels[static_cast<std::size_t>(row) * width + column] = static_cast<std::uint8_t>(gray + 0.5);
        }
    }
    NSData* bytes = [NSData dataWithBytes:pixels.data() length:pixels.size()];
    CGDataProviderRef provider = CGDataProviderCreateWithCFData((__bridge CFDataRef)bytes);
    CGColorSpaceRef graySpace = CGColorSpaceCreateDeviceGray();
    CGImageRef bitmap = CGImageCreate(width, height, 8, 8, width, graySpace, kCGImageAlphaNone,
                                      provider, nullptr, false, kCGRenderingIntentDefault);
    NSImage* image = bitmap ? [[NSImage alloc] initWithCGImage:bitmap size:NSZeroSize] : nil;
    if (bitmap) {
        CGImageRelease(bitmap);
    }
    CGColorSpaceRelease(graySpace);
    CGDataProviderRelease(provider);
    return image;
}

NSString* diagnosticText(const std::string& message) {
    return [NSString stringWithUTF8String:message.c_str()] ?: @"DICOM operation failed.";
}

bool localLocation(NSURL* url) {
    NSNumber* local = nil;
    NSNumber* ubiquitous = nil;
    [url getResourceValue:&local forKey:NSURLVolumeIsLocalKey error:nullptr];
    [url getResourceValue:&ubiquitous forKey:NSURLIsUbiquitousItemKey error:nullptr];
    return url.fileURL && local.boolValue && !ubiquitous.boolValue;
}

NSStackView* row(NSArray<NSView*>* views, CGFloat spacing = 8) {
    NSStackView* stack = [NSStackView stackViewWithViews:views];
    stack.orientation = NSUserInterfaceLayoutOrientationHorizontal;
    stack.alignment = NSLayoutAttributeCenterY;
    stack.spacing = spacing;
    return stack;
}

NSTextField* label(NSString* title) {
    return [NSTextField labelWithString:title];
}

NSTextField* sectionLabel(NSString* title) {
    NSTextField* text = label(title);
    text.font = [NSFont systemFontOfSize:13 weight:NSFontWeightSemibold];
    return text;
}

NSTextField* numberInput(NSInteger value, id target, SEL action) {
    NSTextField* field = [[NSTextField alloc] initWithFrame:NSZeroRect];
    NSNumberFormatter* formatter = [[NSNumberFormatter alloc] init];
    formatter.allowsFloats = NO;
    formatter.minimum = @0;
    formatter.maximum = @(UINT32_MAX);
    field.formatter = formatter;
    field.alignment = NSTextAlignmentRight;
    field.integerValue = value;
    field.target = target;
    field.action = action;
    [field.widthAnchor constraintEqualToConstant:64].active = YES;
    return field;
}

}  // namespace

@interface RoiSliceView : NSView
@property(nonatomic, strong) NSImage* image;
@property(nonatomic) NSSize physicalSize;
@property(nonatomic) NSSize rasterSize;
@property(nonatomic) CGFloat zoom;
@property(nonatomic) NSRect selection;
@property(nonatomic) BOOL sliceInSelection;
@property(nonatomic) BOOL acceptsSelection;
@property(nonatomic, copy) void (^onSelect)(NSPoint, NSPoint, BOOL);
- (void)layoutForViewport:(NSSize)viewport preserveCenter:(BOOL)preserveCenter;
@end

@implementation RoiSliceView {
    NSPoint _dragStart;
    BOOL _dragging;
}

- (BOOL)isFlipped { return YES; }
- (BOOL)isOpaque { return YES; }

- (NSRect)imageRect {
    if (!self.image || self.physicalSize.width <= 0 || self.physicalSize.height <= 0) {
        return NSZeroRect;
    }
    const NSSize view = self.bounds.size;
    const NSSize size = self.physicalSize;
    const CGFloat fit = std::min(view.width / size.width, view.height / size.height);
    const auto width = size.width * fit;
    const auto height = size.height * fit;
    return NSMakeRect((view.width - width) / 2, (view.height - height) / 2, width, height);
}

- (void)layoutForViewport:(NSSize)viewport preserveCenter:(BOOL)preserveCenter {
    if (viewport.width < 1 || viewport.height < 1) {
        return;
    }
    const NSRect oldImage = self.imageRect;
    NSClipView* clip = self.enclosingScrollView.contentView;
    const NSRect oldViewport = clip.bounds;
    const NSPoint center = preserveCenter && !NSIsEmptyRect(oldImage) ? NSMakePoint(
        (NSMidX(oldViewport) - NSMinX(oldImage)) / NSWidth(oldImage),
        (NSMidY(oldViewport) - NSMinY(oldImage)) / NSHeight(oldImage)) : NSMakePoint(0.5, 0.5);
    NSSize document = viewport;
    if (self.image) {
        const NSSize size = self.physicalSize;
        const CGFloat scale = std::min(viewport.width / size.width, viewport.height / size.height) * self.zoom;
        document.width = std::max(viewport.width, std::ceil(size.width * scale));
        document.height = std::max(viewport.height, std::ceil(size.height * scale));
    }
    [self setFrameSize:document];
    const NSRect image = self.imageRect;
    NSPoint offset = NSMakePoint(NSMinX(image) + center.x * NSWidth(image) - viewport.width / 2,
                                 NSMinY(image) + center.y * NSHeight(image) - viewport.height / 2);
    offset.x = std::clamp(offset.x, 0.0, document.width - viewport.width);
    offset.y = std::clamp(offset.y, 0.0, document.height - viewport.height);
    [clip scrollToPoint:offset];
    [self.enclosingScrollView reflectScrolledClipView:clip];
    self.needsDisplay = YES;
}

- (void)drawRect:(NSRect)dirtyRect {
    [[NSColor colorWithWhite:0.035 alpha:1] setFill];
    NSRectFill(dirtyRect);
    const NSRect image = self.imageRect;
    if (!self.image || NSIsEmptyRect(image)) {
        NSString* prompt = @"Open a local DICOM series";
        NSDictionary* style = @{NSForegroundColorAttributeName: NSColor.secondaryLabelColor,
                                NSFontAttributeName: [NSFont systemFontOfSize:17 weight:NSFontWeightMedium]};
        const NSSize size = [prompt sizeWithAttributes:style];
        [prompt drawAtPoint:NSMakePoint(NSMidX(self.bounds) - size.width / 2,
                                        NSMidY(self.bounds) - size.height / 2) withAttributes:style];
        return;
    }
    NSGraphicsContext.currentContext.imageInterpolation = NSImageInterpolationNone;
    [self.image drawInRect:image fromRect:NSZeroRect operation:NSCompositingOperationSourceOver
                  fraction:1 respectFlipped:YES hints:nil];
    const CGFloat dx = image.size.width / self.rasterSize.width;
    const CGFloat dy = image.size.height / self.rasterSize.height;
    const NSRect box = NSMakeRect(image.origin.x + dx * self.selection.origin.x,
                                  image.origin.y + dy * self.selection.origin.y,
                                  dx * self.selection.size.width, dy * self.selection.size.height);
    NSBezierPath* outline = [NSBezierPath bezierPathWithRect:box];
    outline.lineWidth = 2;
    if (!self.sliceInSelection) {
        const CGFloat dashes[] = {5, 4};
        [outline setLineDash:dashes count:2 phase:0];
    }
    [NSColor.systemCyanColor setStroke];
    [outline stroke];
}

- (NSPoint)rasterPoint:(NSEvent*)event {
    const NSPoint cursor = [self convertPoint:event.locationInWindow fromView:nil];
    const NSRect rect = self.imageRect;
    const auto u = (cursor.x - NSMinX(rect)) / NSWidth(rect) * self.rasterSize.width;
    const auto v = (cursor.y - NSMinY(rect)) / NSHeight(rect) * self.rasterSize.height;
    return NSMakePoint(std::clamp(std::floor(u), 0.0, self.rasterSize.width - 1),
                       std::clamp(std::floor(v), 0.0, self.rasterSize.height - 1));
}

- (void)mouseDown:(NSEvent*)event {
    if (self.acceptsSelection && self.image &&
        NSPointInRect([self convertPoint:event.locationInWindow fromView:nil], self.imageRect)) {
        _dragStart = [self rasterPoint:event];
        _dragging = YES;
    }
}

- (void)mouseDragged:(NSEvent*)event {
    if (_dragging && self.acceptsSelection) {
        self.onSelect(_dragStart, [self rasterPoint:event], NO);
    }
}

- (void)mouseUp:(NSEvent*)event {
    if (_dragging && self.acceptsSelection) {
        const NSPoint stop = [self rasterPoint:event];
        if (!NSEqualPoints(_dragStart, stop)) {
            self.onSelect(_dragStart, stop, YES);
        }
    }
    _dragging = NO;
}
@end

@interface RoiApp : NSObject <NSApplicationDelegate, NSWindowDelegate>
@property(nonatomic, strong) NSURL* initialFolder;
@end

@implementation RoiApp {
    NSWindow* _window;
    NSButton* _openButton;
    NSButton* _exportButton;
    NSSegmentedControl* _planes;
    NSSegmentedControl* _step;
    NSTextField* _sliceIndex;
    NSSlider* _sliceSlider;
    NSTextField* _sliceLabel;
    NSTextField* _slicePosition;
    NSScrollView* _scroller;
    RoiSliceView* _preview;
    NSProgressIndicator* _progress;
    NSTextField* _status;
    NSTextField* _boxSize;
    NSTextField* _physicalSize;
    NSTextField* _windowReadout;
    NSTextField* _zoomReadout;
    NSPopUpButton* _preset;
    NSSlider* _level;
    NSSlider* _width;
    NSSlider* _zoom;
    NSArray<NSTextField*>* _firstFields;
    NSArray<NSTextField*>* _lastFields;
    NSArray<NSControl*>* _volumeControls;
    std::shared_ptr<const dicomnav::DicomVolume> _volume;
    Index _position;
    Selection _selection;
    BOOL _busy;
}

- (void)applicationDidFinishLaunching:(NSNotification*)notification {
    (void)notification;
    [self buildWindow];
    if (self.initialFolder) {
        [self loadFolder:self.initialFolder];
    }
}

- (BOOL)applicationShouldTerminateAfterLastWindowClosed:(NSApplication*)sender {
    (void)sender;
    return YES;
}

- (void)buildWindow {
    _window = [[NSWindow alloc] initWithContentRect:NSMakeRect(0, 0, 1170, 790)
                                         styleMask:NSWindowStyleMaskTitled | NSWindowStyleMaskClosable |
                                                   NSWindowStyleMaskMiniaturizable | NSWindowStyleMaskResizable
                                           backing:NSBackingStoreBuffered defer:NO];
    _window.minSize = NSMakeSize(800, 680);
    _window.releasedWhenClosed = NO;
    _window.title = @"DicomNavXR ROI Selector";
    _window.appearance = [NSAppearance appearanceNamed:NSAppearanceNameDarkAqua];
    _window.delegate = self;
    NSView* content = _window.contentView;

    _openButton = [NSButton buttonWithTitle:@"Open DICOM Folder…" target:self action:@selector(openFolder:)];
    _openButton.keyEquivalent = @"o";
    _openButton.keyEquivalentModifierMask = NSEventModifierFlagCommand;
    _exportButton = [NSButton buttonWithTitle:@"Export ROI…" target:self action:@selector(exportFolder:)];
    _exportButton.bezelColor = NSColor.systemBlueColor;
    _exportButton.keyEquivalent = @"s";
    _exportButton.keyEquivalentModifierMask = NSEventModifierFlagCommand;
    _planes = [NSSegmentedControl segmentedControlWithLabels:@[@"Axial", @"Coronal", @"Sagittal"]
                                                  trackingMode:NSSegmentSwitchTrackingSelectOne
                                                         target:self action:@selector(planeChanged:)];
    _planes.selectedSegment = 0;
    NSView* spacer = [[NSView alloc] init];
    [spacer setContentHuggingPriority:NSLayoutPriorityDefaultLow forOrientation:NSLayoutConstraintOrientationHorizontal];
    NSStackView* toolbar = row(@[_openButton, _planes, spacer, _exportButton], 14);

    _scroller = [[NSScrollView alloc] init];
    _scroller.hasVerticalScroller = YES;
    _scroller.hasHorizontalScroller = YES;
    _scroller.autohidesScrollers = YES;
    _scroller.scrollerStyle = NSScrollerStyleOverlay;
    _scroller.drawsBackground = YES;
    _scroller.backgroundColor = NSColor.blackColor;
    _preview = [[RoiSliceView alloc] initWithFrame:NSMakeRect(0, 0, 560, 560)];
    _preview.zoom = 1;
    __weak RoiApp* weakSelf = self;
    _preview.onSelect = ^(NSPoint from, NSPoint to, BOOL finished) {
        [weakSelf selectFrom:from to:to finished:finished];
    };
    _scroller.documentView = _preview;

    _sliceLabel = label(@"Slice Z");
    _sliceIndex = numberInput(0, self, @selector(sliceIndexChanged:));
    _sliceSlider = [NSSlider sliderWithValue:0 minValue:0 maxValue:1 target:self action:@selector(sliceChanged:)];
    _sliceSlider.continuous = YES;
    _step = [NSSegmentedControl segmentedControlWithLabels:@[@"−", @"+"]
                                              trackingMode:NSSegmentSwitchTrackingMomentary
                                                     target:self action:@selector(stepSlice:)];
    _slicePosition = label(@"");
    _slicePosition.textColor = NSColor.secondaryLabelColor;
    NSStackView* navigation = row(@[_sliceLabel, _sliceIndex, _step, _sliceSlider, _slicePosition]);

    NSMutableArray<NSArray<NSView*>*>* cells = [NSMutableArray arrayWithObject:@[label(@"Axis"), label(@"First"), label(@"Last")]];
    NSMutableArray<NSTextField*>* firsts = [NSMutableArray array];
    NSMutableArray<NSTextField*>* lasts = [NSMutableArray array];
    for (std::size_t axis = 0; axis < 3; ++axis) {
        NSTextField* first = numberInput(0, self, @selector(applyBounds:));
        NSTextField* last = numberInput(0, self, @selector(applyBounds:));
        [firsts addObject:first];
        [lasts addObject:last];
        [cells addObject:@[label([NSString stringWithFormat:@"%c", axes[axis]]), first, last]];
    }
    _firstFields = firsts;
    _lastFields = lasts;
    NSGridView* bounds = [NSGridView gridViewWithViews:cells];
    bounds.columnSpacing = 12;
    bounds.rowSpacing = 6;
    NSButton* apply = [NSButton buttonWithTitle:@"Apply Bounds" target:self action:@selector(applyBounds:)];
    NSButton* reset = [NSButton buttonWithTitle:@"Reset Box" target:self action:@selector(resetBounds:)];
    NSButton* setFirst = [NSButton buttonWithTitle:@"First = Slice" target:self action:@selector(captureFirst:)];
    NSButton* setLast = [NSButton buttonWithTitle:@"Last = Slice" target:self action:@selector(captureLast:)];
    _boxSize = label(@"—");
    _boxSize.font = [NSFont monospacedDigitSystemFontOfSize:14 weight:NSFontWeightMedium];
    _physicalSize = label(@"");
    _physicalSize.textColor = NSColor.secondaryLabelColor;

    _preset = [[NSPopUpButton alloc] initWithFrame:NSZeroRect pullsDown:NO];
    [_preset addItemsWithTitles:@[@"Contrast CT", @"Soft Tissue", @"Bone", @"Lung", @"Custom"]];
    _preset.target = self;
    _preset.action = @selector(presetChanged:);
    _level = [NSSlider sliderWithValue:250 minValue:-1200 maxValue:1200 target:self action:@selector(windowChanged:)];
    _width = [NSSlider sliderWithValue:700 minValue:1 maxValue:3000 target:self action:@selector(windowChanged:)];
    for (NSSlider* slider in @[_level, _width]) {
        slider.continuous = YES;
        [slider.widthAnchor constraintEqualToConstant:175].active = YES;
    }
    _windowReadout = label(@"L 250 · W 700 HU");
    _windowReadout.textColor = NSColor.secondaryLabelColor;
    _zoom = [NSSlider sliderWithValue:1 minValue:1 maxValue:6 target:self action:@selector(zoomChanged:)];
    _zoom.continuous = YES;
    [_zoom.widthAnchor constraintEqualToConstant:175].active = YES;
    _zoomReadout = label(@"Fit");

    NSTextField* instructions = [NSTextField wrappingLabelWithString:@"Drag a box on the slice, or enter inclusive voxel indices."];
    instructions.textColor = NSColor.secondaryLabelColor;
    [instructions.widthAnchor constraintEqualToConstant:240].active = YES;
    NSBox* mainRule = [[NSBox alloc] init];
    mainRule.boxType = NSBoxSeparator;
    [mainRule.widthAnchor constraintEqualToConstant:240].active = YES;
    NSStackView* sidebar = [NSStackView stackViewWithViews:@[
        sectionLabel(@"ROI bounds"), instructions, bounds, row(@[apply, reset]), row(@[setFirst, setLast]),
        _boxSize, _physicalSize, mainRule, sectionLabel(@"Window and level"), _preset,
        row(@[label(@"Level"), _level]), row(@[label(@"Width"), _width]), _windowReadout,
        sectionLabel(@"Preview zoom"), row(@[_zoom, _zoomReadout])
    ]];
    sidebar.orientation = NSUserInterfaceLayoutOrientationVertical;
    sidebar.alignment = NSLayoutAttributeLeading;
    sidebar.spacing = 9;
    [sidebar.widthAnchor constraintEqualToConstant:250].active = YES;

    _status = label(@"Choose one locally stored CT series.");
    _status.textColor = NSColor.secondaryLabelColor;
    _status.lineBreakMode = NSLineBreakByTruncatingTail;
    [_status setContentCompressionResistancePriority:NSLayoutPriorityDefaultLow
                                      forOrientation:NSLayoutConstraintOrientationHorizontal];
    _progress = [[NSProgressIndicator alloc] init];
    _progress.minValue = 0;
    _progress.maxValue = 100;
    _progress.controlSize = NSControlSizeSmall;
    [_progress.widthAnchor constraintEqualToConstant:140].active = YES;
    NSStackView* footer = row(@[_status, _progress]);
    NSBox* footerRule = [[NSBox alloc] init];
    footerRule.boxType = NSBoxSeparator;

    for (NSView* view in @[toolbar, _scroller, sidebar, navigation, footerRule, footer]) {
        view.translatesAutoresizingMaskIntoConstraints = NO;
        [content addSubview:view];
    }
    [NSLayoutConstraint activateConstraints:@[
        [toolbar.topAnchor constraintEqualToAnchor:content.topAnchor constant:16],
        [toolbar.leadingAnchor constraintEqualToAnchor:content.leadingAnchor constant:16],
        [toolbar.trailingAnchor constraintEqualToAnchor:content.trailingAnchor constant:-16],
        [_scroller.topAnchor constraintEqualToAnchor:toolbar.bottomAnchor constant:14],
        [_scroller.leadingAnchor constraintEqualToAnchor:toolbar.leadingAnchor],
        [_scroller.trailingAnchor constraintEqualToAnchor:sidebar.leadingAnchor constant:-18],
        [_scroller.bottomAnchor constraintEqualToAnchor:navigation.topAnchor constant:-10],
        [sidebar.topAnchor constraintEqualToAnchor:_scroller.topAnchor],
        [sidebar.trailingAnchor constraintEqualToAnchor:toolbar.trailingAnchor],
        [navigation.leadingAnchor constraintEqualToAnchor:_scroller.leadingAnchor],
        [navigation.trailingAnchor constraintEqualToAnchor:_scroller.trailingAnchor],
        [navigation.bottomAnchor constraintEqualToAnchor:footerRule.topAnchor constant:-12],
        [footerRule.leadingAnchor constraintEqualToAnchor:toolbar.leadingAnchor],
        [footerRule.trailingAnchor constraintEqualToAnchor:toolbar.trailingAnchor],
        [footerRule.bottomAnchor constraintEqualToAnchor:footer.topAnchor constant:-8],
        [footer.leadingAnchor constraintEqualToAnchor:toolbar.leadingAnchor],
        [footer.trailingAnchor constraintEqualToAnchor:toolbar.trailingAnchor],
        [footer.bottomAnchor constraintEqualToAnchor:content.bottomAnchor constant:-11],
    ]];
    _volumeControls = [@[_exportButton, _planes, _sliceIndex, _sliceSlider, _step, apply, reset, setFirst, setLast,
                         _preset, _level, _width, _zoom] arrayByAddingObjectsFromArray:
                       [_firstFields arrayByAddingObjectsFromArray:_lastFields]];
    [self updateEnabledControls];
    [_window center];
    [_window makeKeyAndOrderFront:nil];
    if (@available(macOS 14.0, *)) {
        [NSApp activate];
    } else {
        [NSApp activateIgnoringOtherApps:YES];
    }
    [self layoutPreview:NO];
}

- (void)windowDidResize:(NSNotification*)notification {
    (void)notification;
    [self layoutPreview:YES];
}

- (void)layoutPreview:(BOOL)preserveCenter {
    [_preview layoutForViewport:_scroller.contentView.bounds.size preserveCenter:preserveCenter];
}

- (void)updateEnabledControls {
    _openButton.enabled = !_busy;
    for (NSControl* control in _volumeControls) {
        control.enabled = !_busy && static_cast<bool>(_volume);
    }
    _preview.acceptsSelection = !_busy && static_cast<bool>(_volume);
    _progress.hidden = !_busy;
}

- (void)openFolder:(id)sender {
    (void)sender;
    NSOpenPanel* panel = NSOpenPanel.openPanel;
    panel.canChooseDirectories = YES;
    panel.canChooseFiles = NO;
    panel.canDownloadUbiquitousContents = NO;
    panel.canResolveUbiquitousConflicts = NO;
    panel.prompt = @"Open Series";
    [panel beginSheetModalForWindow:_window completionHandler:^(NSModalResponse result) {
        if (result == NSModalResponseOK) {
            [self loadFolder:panel.URL];
        }
    }];
}

- (void)loadFolder:(NSURL*)folder {
    if (_busy || !localLocation(folder)) {
        _status.stringValue = @"Select a folder on a local disk.";
        return;
    }
    _busy = YES;
    _progress.indeterminate = NO;
    _progress.doubleValue = 0;
    _status.stringValue = @"Reading DICOM headers…";
    [self updateEnabledControls];
    const std::filesystem::path path(folder.fileSystemRepresentation);
    dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0), ^{
        NSString* diagnostic = nil;
        std::shared_ptr<const dicomnav::DicomVolume> volume;
        try {
            auto result = dicomnav::roi::import_directory(path, [self](std::size_t completed, std::size_t total) {
                if (completed % 32 == 0 || completed == total / 2 || completed == total) {
                    const auto phase = completed <= total / 2 ? @"Reading DICOM headers" : @"Decoding CT slices";
                    const auto count = completed <= total / 2 ? completed : completed - total / 2;
                    dispatch_async(dispatch_get_main_queue(), ^{
                        _progress.doubleValue = 100.0 * completed / total;
                        _status.stringValue = [NSString stringWithFormat:@"%@  %zu / %zu", phase, count, total / 2];
                    });
                }
            });
            if (result.volume) {
                volume = std::make_shared<dicomnav::DicomVolume>(std::move(*result.volume));
            } else {
                diagnostic = diagnosticText(result.diagnostic);
            }
        } catch (const std::filesystem::filesystem_error&) {
            diagnostic = @"Cannot read the local DICOM folder.";
        } catch (const std::exception&) {
            diagnostic = @"Cannot load the CT volume.";
        }
        dispatch_async(dispatch_get_main_queue(), ^{
            _busy = NO;
            if (volume) {
                _volume = volume;
                const auto [x, y, z] = volumeDimensions(*_volume);
                const auto [sx, sy, sz] = volumeSpacing(*_volume);
                _position = {x / 2, y / 2, z / 2};
                _planes.selectedSegment = 0;
                _zoom.doubleValue = 1;
                _preview.zoom = 1;
                _zoomReadout.stringValue = @"Fit";
                [self resetBounds:nil];
                [self refreshSlice:NO];
                _status.stringValue = [NSString stringWithFormat:@"Loaded %u × %u × %u  ·  %.3g × %.3g × %.3g mm per voxel", x, y, z, sx, sy, sz];
            } else {
                _status.stringValue = diagnostic;
            }
            [self updateEnabledControls];
        });
    });
}

- (Plane)activePlane { return planes[static_cast<std::size_t>(_planes.selectedSegment)]; }

- (void)refreshSlice:(BOOL)preserveCenter {
    if (!_volume) {
        return;
    }
    const auto plane = [self activePlane];
    const auto dims = volumeDimensions(*_volume);
    const auto spacing = volumeSpacing(*_volume);
    const auto current = _position[plane.normal];
    const NSSize size = NSMakeSize(dims[plane.horizontal], dims[plane.vertical]);
    _preview.rasterSize = size;
    _preview.physicalSize = NSMakeSize(size.width * spacing[plane.horizontal], size.height * spacing[plane.vertical]);
    _preview.image = sliceImage(*_volume, plane, current, _level.doubleValue, _width.doubleValue);
    _sliceLabel.stringValue = [NSString stringWithFormat:@"Slice %c", axes[plane.normal]];
    _sliceSlider.maxValue = dims[plane.normal] - 1;
    _sliceSlider.integerValue = current;
    _sliceIndex.integerValue = current;
    _sliceSlider.enabled = !_busy && dims[plane.normal] > 1;
    [self refreshSelection];
    [self layoutPreview:preserveCenter];
}

- (void)planeChanged:(id)sender {
    (void)sender;
    [self refreshSlice:NO];
}

- (void)goToSlice:(NSInteger)requested {
    if (!_volume) {
        return;
    }
    const auto axis = [self activePlane].normal;
    const NSInteger limit = volumeDimensions(*_volume)[axis] - 1;
    _position[axis] = static_cast<std::uint32_t>(std::clamp(requested, NSInteger{0}, limit));
    [self refreshSlice:YES];
}

- (void)sliceChanged:(id)sender {
    (void)sender;
    [self goToSlice:std::lround(_sliceSlider.doubleValue)];
}

- (void)sliceIndexChanged:(id)sender {
    (void)sender;
    [self goToSlice:_sliceIndex.integerValue];
}

- (void)stepSlice:(NSSegmentedControl*)control {
    [self goToSlice:static_cast<NSInteger>(_position[[self activePlane].normal]) +
                     (control.selectedSegment == 0 ? -1 : 1)];
}

- (void)refreshSelection {
    if (!_volume) {
        return;
    }
    const auto plane = [self activePlane];
    const auto dimensions = volumeDimensions(*_volume);
    const auto selectedSize = _selection.box().size;
    const auto& first = _selection.first;
    const auto& last = _selection.last;
    const auto vertical = plane.reverseVertical ? dimensions[plane.vertical] - last[plane.vertical] - 1 :
                                                  first[plane.vertical];
    const auto current = _position[plane.normal];
    _preview.selection = NSMakeRect(first[plane.horizontal], vertical,
                                    last[plane.horizontal] - first[plane.horizontal] + 1,
                                    last[plane.vertical] - first[plane.vertical] + 1);
    _preview.sliceInSelection = current >= first[plane.normal] && current <= last[plane.normal];
    _preview.needsDisplay = YES;
    _slicePosition.stringValue = [NSString stringWithFormat:@"of %u  ·  %@", dimensions[plane.normal] - 1,
                                  _preview.sliceInSelection ? @"in ROI" : @"outside ROI"];
    _boxSize.stringValue = [NSString stringWithFormat:@"%u × %u × %u voxels", selectedSize.x, selectedSize.y, selectedSize.z];
    const auto [x, y, z] = volumeSpacing(*_volume);
    _physicalSize.stringValue = [NSString stringWithFormat:@"%.1f × %.1f × %.1f mm", x * selectedSize.x,
                                 y * selectedSize.y, z * selectedSize.z];
}

- (void)showBounds {
    for (std::size_t axis = 0; axis < 3; ++axis) {
        _firstFields[axis].integerValue = _selection.first[axis];
        _lastFields[axis].integerValue = _selection.last[axis];
    }
    [self refreshSelection];
}

- (void)resetBounds:(id)sender {
    (void)sender;
    if (_volume) {
        const auto [x, y, z] = volumeDimensions(*_volume);
        _selection = {{0, 0, 0}, {x - 1, y - 1, z - 1}};
        [self showBounds];
    }
}

- (BOOL)applyEditedBounds {
    if (!_volume || ![_window makeFirstResponder:nil]) {
        return NO;
    }
    Selection next;
    for (std::size_t axis = 0; axis < 3; ++axis) {
        if (!_firstFields[axis].stringValue.length || !_lastFields[axis].stringValue.length) {
            _status.stringValue = @"Enter a first and last voxel for each axis.";
            return NO;
        }
        next.first[axis] = static_cast<std::uint32_t>(_firstFields[axis].integerValue);
        next.last[axis] = static_cast<std::uint32_t>(_lastFields[axis].integerValue);
    }
    if (!next.valid(volumeDimensions(*_volume))) {
        _status.stringValue = @"Bounds must fit the source grid and include at least two Z slices.";
        return NO;
    }
    _selection = next;
    [self showBounds];
    return YES;
}

- (void)applyBounds:(id)sender {
    (void)sender;
    if ([self applyEditedBounds]) {
        _status.stringValue = @"ROI bounds updated.";
    }
}

- (void)selectFrom:(NSPoint)first to:(NSPoint)last finished:(BOOL)finished {
    if (!_volume) {
        return;
    }
    const auto plane = [self activePlane];
    const auto dims = volumeDimensions(*_volume);
    Selection next = _selection;
    next.first[plane.horizontal] = static_cast<std::uint32_t>(std::min(first.x, last.x));
    next.last[plane.horizontal] = static_cast<std::uint32_t>(std::max(first.x, last.x));
    const auto top = static_cast<std::uint32_t>(std::min(first.y, last.y));
    const auto bottom = static_cast<std::uint32_t>(std::max(first.y, last.y));
    next.first[plane.vertical] = plane.reverseVertical ? dims[plane.vertical] - bottom - 1 : top;
    next.last[plane.vertical] = plane.reverseVertical ? dims[plane.vertical] - top - 1 : bottom;
    if (next.valid(dims)) {
        _selection = next;
        [self showBounds];
    } else if (finished) {
        _status.stringValue = @"Select a range spanning at least two Z slices.";
    }
}

- (void)captureSliceBound:(BOOL)first {
    if (!_volume) {
        return;
    }
    const auto axis = [self activePlane].normal;
    Selection next = _selection;
    (first ? next.first : next.last)[axis] = _position[axis];
    if (next.valid(volumeDimensions(*_volume))) {
        _selection = next;
        [self showBounds];
    } else {
        _status.stringValue = @"This slice would leave an empty or single-slice ROI.";
    }
}

- (void)captureFirst:(id)sender { (void)sender; [self captureSliceBound:YES]; }
- (void)captureLast:(id)sender { (void)sender; [self captureSliceBound:NO]; }

- (void)windowChanged:(id)sender {
    (void)sender;
    [_preset selectItemWithTitle:@"Custom"];
    [self refreshWindow];
}

- (void)presetChanged:(id)sender {
    (void)sender;
    constexpr std::array<std::array<double, 2>, 4> windows{{{250, 700}, {40, 400}, {450, 1600}, {-600, 1500}}};
    const auto index = static_cast<std::size_t>(_preset.indexOfSelectedItem);
    if (index < windows.size()) {
        _level.doubleValue = windows[index][0];
        _width.doubleValue = windows[index][1];
        [self refreshWindow];
    }
}

- (void)refreshWindow {
    _windowReadout.stringValue = [NSString stringWithFormat:@"L %.0f · W %.0f HU", _level.doubleValue, _width.doubleValue];
    [self refreshSlice:YES];
}

- (void)zoomChanged:(id)sender {
    (void)sender;
    _preview.zoom = _zoom.doubleValue;
    _zoomReadout.stringValue = _preview.zoom <= 1.01 ? @"Fit" : [NSString stringWithFormat:@"%.1f×", _preview.zoom];
    [self layoutPreview:YES];
}

- (void)exportFolder:(id)sender {
    (void)sender;
    if (_busy || ![self applyEditedBounds]) {
        return;
    }
    NSSavePanel* panel = NSSavePanel.savePanel;
    panel.directoryURL = [NSFileManager.defaultManager URLsForDirectory:NSDownloadsDirectory
                                                             inDomains:NSUserDomainMask].firstObject;
    panel.nameFieldStringValue = @"CT-ROI";
    panel.prompt = @"Export New Folder";
    panel.message = @"Create a new folder for the derived DICOM series.";
    [panel beginSheetModalForWindow:_window completionHandler:^(NSModalResponse result) {
        if (result == NSModalResponseOK) {
            [self exportTo:panel.URL];
        }
    }];
}

- (void)exportTo:(NSURL*)destination {
    if (!localLocation(destination.URLByDeletingLastPathComponent)) {
        _status.stringValue = @"Select a destination on a local disk.";
        return;
    }
    const std::shared_ptr volume = _volume;
    const VoxelBox box = _selection.box();
    const std::filesystem::path path(destination.fileSystemRepresentation);
    _busy = YES;
    _progress.indeterminate = YES;
    [_progress startAnimation:nil];
    _status.stringValue = @"Writing and verifying the DICOM crop…";
    [self updateEnabledControls];
    dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0), ^{
        NSString* outcome;
        try {
            const auto geometry = dicomnav::roi::export_crop(path, *volume, box);
            const auto [x, y, z] = geometry.dimensions;
            outcome = [NSString stringWithFormat:@"Export complete  ·  %u × %u × %u voxels", x, y, z];
        } catch (const std::filesystem::filesystem_error&) {
            outcome = @"Cannot write the selected local export directory.";
        } catch (const std::exception& error) {
            outcome = diagnosticText(error.what());
        }
        dispatch_async(dispatch_get_main_queue(), ^{
            _busy = NO;
            [_progress stopAnimation:nil];
            _status.stringValue = outcome;
            [self updateEnabledControls];
        });
    });
}
@end

int main(int argc, const char* argv[]) {
    @autoreleasepool {
        NSApplication* app = NSApplication.sharedApplication;
        [app setActivationPolicy:NSApplicationActivationPolicyRegular];
        RoiApp* delegate = [[RoiApp alloc] init];
        if (argc == 2 && argv[1][0] != '-') {
            NSString* directory = [NSFileManager.defaultManager stringWithFileSystemRepresentation:argv[1]
                                                                                             length:std::strlen(argv[1])];
            delegate.initialFolder = [NSURL fileURLWithPath:directory isDirectory:YES];
        }
        NSMenu* menuBar = [[NSMenu alloc] init];
        NSMenuItem* appMenuItem = [[NSMenuItem alloc] init];
        NSMenu* appMenu = [[NSMenu alloc] initWithTitle:@"DicomNavXR ROI Selector"];
        [appMenu addItemWithTitle:@"Quit DicomNavXR ROI Selector" action:@selector(terminate:) keyEquivalent:@"q"];
        appMenuItem.submenu = appMenu;
        [menuBar addItem:appMenuItem];
        app.mainMenu = menuBar;
        app.delegate = delegate;
        [app run];
    }
    return EXIT_SUCCESS;
}
