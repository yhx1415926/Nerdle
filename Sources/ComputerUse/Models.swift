import AppKit
import CoreGraphics
import Foundation

/// Computer Use 的错误。描述为中文，直接返回给调用者（命令行或 MCP 客户端）。
public enum CUError: Error, CustomStringConvertible {
    case permission(String)
    case notFound(String)
    case denied(String)
    case stopped
    case takeover
    case invalid(String)
    case failed(String)

    public var description: String {
        switch self {
        case .permission(let s): return "缺少系统权限：\(s)"
        case .notFound(let s): return "找不到：\(s)"
        case .denied(let s): return "已拒绝：\(s)"
        case .stopped: return "已急停（⌃⌥⌘.）。调用 resume 或重新启动后才能继续操作。"
        case .takeover: return "检测到用户移动了鼠标，已暂停自动操作（用户接管）。确认后再继续。"
        case .invalid(let s): return "参数错误：\(s)"
        case .failed(let s): return "操作失败：\(s)"
        }
    }
}

public struct AppInfo: Codable, Equatable {
    public let name: String
    public let bundleID: String?
    public let pid: Int32
    public let active: Bool
    public let hidden: Bool
}

public struct WindowInfo: Codable, Equatable {
    public let id: UInt32
    public let pid: Int32
    public let app: String
    public let title: String
    public let frame: CGRect  // 全局坐标（点），左上角为原点
    public let layer: Int
}

/// 一张截图及其坐标映射：截图像素 (px, py) 对应屏幕点 origin + (px, py) × pointsPerPixel。
public struct Shot {
    public let image: CGImage
    public let origin: CGPoint
    public let pointsPerPixel: CGFloat
    public let source: String

    public init(image: CGImage, origin: CGPoint, pointsPerPixel: CGFloat, source: String) {
        self.image = image
        self.origin = origin
        self.pointsPerPixel = pointsPerPixel
        self.source = source
    }

    public var width: Int { image.width }
    public var height: Int { image.height }

    public func toScreen(_ p: CGPoint) -> CGPoint {
        CGPoint(x: origin.x + p.x * pointsPerPixel, y: origin.y + p.y * pointsPerPixel)
    }

    public func toImage(_ p: CGPoint) -> CGPoint {
        CGPoint(x: (p.x - origin.x) / pointsPerPixel, y: (p.y - origin.y) / pointsPerPixel)
    }

    public func png() -> Data { ImageCodec.png(image) }
}

public enum CoordSpace: String {
    case screenshot  // 最近一次截图的像素坐标
    case screen  // 全局屏幕坐标（点）
}

public enum MouseButton: String {
    case left, right, middle
}
