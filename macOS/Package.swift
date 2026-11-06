// swift-tools-version: 5.10
import PackageDescription
let package = Package(
    name: "NerdleDesktop",
    platforms: [.macOS(.v14)],
    products: [.executable(name: "NerdleApp", targets: ["NerdleApp"])],
    dependencies: [.package(name: "Nerdle", path: "..")],
    targets: [
        .target(name: "NerdleKit", dependencies: [.product(name: "CNerdle", package: "Nerdle")]),
        .executableTarget(name: "NerdleApp", dependencies: ["NerdleKit"]),
        .testTarget(name: "NerdleKitTests", dependencies: ["NerdleKit"]),
        .testTarget(name: "NerdleAppTests", dependencies: ["NerdleApp", "NerdleKit"])
    ], swiftLanguageVersions: [.v5]
)
