// swift-tools-version: 5.10
// Nerdle 的 macOS 部分：
//   CNerdle       C 核心（core/）的 Swift 模块——“保留给 macOS 引用的接口”，以后做原生 App 直接 import
//   ComputerUse   读屏（ScreenCaptureKit）、无障碍树（AX）、OCR（Vision）、鼠标键盘（CGEvent）、按 App 授权与急停
//   cu            ComputerUse 的命令行
//   cu-mcp        把 ComputerUse（和本地 Nerdle 求解器）暴露为 MCP 工具的 stdio 服务器
//   cu-testbench  端到端测试用的 AppKit 窗口
import PackageDescription

let package = Package(
    name: "Nerdle",
    platforms: [.macOS(.v14)],
    products: [
        .library(name: "CNerdle", targets: ["CNerdle"]),
        .library(name: "ComputerUse", targets: ["ComputerUse"]),
        .executable(name: "cu", targets: ["cu"]),
        .executable(name: "cu-mcp", targets: ["cu-mcp"]),
        .executable(name: "cu-testbench", targets: ["cu-testbench"]),
    ],
    targets: [
        .target(
            name: "CNerdle",
            path: "core",
            exclude: ["tests", "data", "Makefile", "build"],
            sources: ["src"],
            publicHeadersPath: "include",
            cSettings: [.define("_GNU_SOURCE"), .unsafeFlags(["-O2"])]
        ),
        .target(
            name: "ComputerUse",
            path: "Sources/ComputerUse",
            linkerSettings: [
                .linkedFramework("AppKit"),
                .linkedFramework("ApplicationServices"),
                .linkedFramework("ScreenCaptureKit"),
                .linkedFramework("Vision"),
                .linkedFramework("Carbon"),
            ]
        ),
        .target(name: "MCPServer", dependencies: ["ComputerUse", "CNerdle"], path: "Sources/MCPServer"),
        .executableTarget(name: "cu", dependencies: ["ComputerUse"], path: "Sources/cu"),
        .executableTarget(name: "cu-mcp", dependencies: ["MCPServer"], path: "Sources/cu-mcp"),
        .executableTarget(
            name: "cu-testbench",
            path: "Sources/cu-testbench",
            linkerSettings: [.linkedFramework("AppKit")]
        ),
        .testTarget(name: "ComputerUseTests", dependencies: ["ComputerUse"], path: "Tests/ComputerUseTests"),
        .testTarget(name: "MCPTests", dependencies: ["MCPServer"], path: "Tests/MCPTests"),
    ]
)
