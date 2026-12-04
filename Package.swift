// swift-tools-version: 5.10
// 根包只把 C 核心（core/）暴露为 Swift 模块 CNerdle；原生 App 在 macOS/Package.swift 中引用它。
import PackageDescription

let package = Package(
    name: "Nerdle",
    platforms: [.macOS(.v14)],
    products: [
        .library(name: "CNerdle", targets: ["CNerdle"]),
    ],
    targets: [
        .target(
            name: "CNerdle",
            path: "core",
            exclude: ["tests", "data", "Makefile", "build"],
            sources: ["src"],
            publicHeadersPath: "include",
            cSettings: [.define("_GNU_SOURCE"), .unsafeFlags(["-O2", "-ffp-contract=off"])]
        ),
    ]
)
