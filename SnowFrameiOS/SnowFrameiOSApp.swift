import SwiftUI

@main
struct SnowFrameiOSApp: App {
    @StateObject private var viewModel = SnowFrameViewModel()
    @Environment(\.scenePhase) private var scenePhase

    var body: some Scene {
        WindowGroup {
            iOSContentView(viewModel: viewModel)
                .preferredColorScheme(.dark)
                .onChange(of: scenePhase) { _, newPhase in
                    viewModel.handleScenePhase(newPhase)
                }
        }
    }
}
