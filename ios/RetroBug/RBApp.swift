// RetroBug — RetroBug contributors. SPDX-License-Identifier: Apache-2.0
//
// The iOS app: the Holo launcher of imported APKs, and the game view. The engine is the same core/ the
// Android app runs (S1); this file is only the entry point.

import SwiftUI
import UIKit

/// The library is landscape. A game whose manifest asks for portrait turns the screen while it runs.
final class Orientation: NSObject, UIApplicationDelegate {
    private static var mask: UIInterfaceOrientationMask = .landscape

    func application(_ application: UIApplication,
                     supportedInterfaceOrientationsFor window: UIWindow?) -> UIInterfaceOrientationMask {
        Self.mask
    }

    static func use(portrait: Bool) {
        mask = portrait ? [.portrait, .portraitUpsideDown] : .landscape
        guard #available(iOS 16.0, *) else {
            let side: UIInterfaceOrientation = portrait ? .portrait : .landscapeRight
            UIDevice.current.setValue(side.rawValue, forKey: "orientation")
            UIViewController.attemptRotationToDeviceOrientation()
            return
        }
        for case let scene as UIWindowScene in UIApplication.shared.connectedScenes {
            var top = scene.windows.first?.rootViewController
            while let controller = top {
                controller.setNeedsUpdateOfSupportedInterfaceOrientations()
                top = controller.presentedViewController
            }
            scene.requestGeometryUpdate(.iOS(interfaceOrientations: mask)) { error in
                AppLog.write("orientation: \(error.localizedDescription)")
            }
        }
    }
}

@main
struct RetroBugApp: App {
    @UIApplicationDelegateAdaptor(Orientation.self) private var orientation

    var body: some Scene {
        WindowGroup {
            LauncherView()
        }
    }
}
