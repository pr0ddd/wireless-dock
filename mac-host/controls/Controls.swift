// SPDX-License-Identifier: GPL-3.0-only
import AppIntents
import AppKit
import SwiftUI
import WidgetKit

// The extension can only reveal the host UI. All hardware changes require
// a gesture in the paired host, which owns the display inventory.
struct ShowBrightness: AppIntent {
    static let title: LocalizedStringResource = "Show Monitor Brightness"
    static let isDiscoverable = false

    @MainActor
    func perform() async throws -> some IntentResult {
        let bundle = Bundle.main
        let host = bundle.bundleURL.deletingLastPathComponent()
            .deletingLastPathComponent().deletingLastPathComponent()
        // The extension sandbox can read its own Info.plist, but the
        // containing application's bundle metadata may be inaccessible.
        let suffix = ".Brightness"
        guard host.pathExtension == "app", let id = bundle.bundleIdentifier,
              id.hasSuffix(suffix),
              let url = URL(string: id.dropLast(suffix.count).lowercased() + "://brightness") else {
            throw CocoaError(.fileNoSuchFile)
        }
        let configuration = NSWorkspace.OpenConfiguration()
        configuration.activates = false
        _ = try await NSWorkspace.shared.open([url], withApplicationAt: host, configuration: configuration)
        return .result()
    }
}

#if !WD_CONTROL_LINK_TEST
@main
struct BrightnessControl: ControlWidget {
    var body: some ControlWidgetConfiguration {
        StaticControlConfiguration(kind: "WirelessDock.MonitorBrightness") {
            ControlWidgetButton(action: ShowBrightness()) {
                Label("Brightness", systemImage: "sun.max.fill")
            }
        }
        .displayName("Monitor Brightness")
        .description("Adjust the backlight of each Wireless Dock display.")
    }
}
#endif
