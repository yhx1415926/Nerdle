import AppKit
import CoreGraphics
import Foundation
import ImageIO
import ScreenCaptureKit
import UniformTypeIdentifiers

/// 截图：ScreenCaptureKit（macOS 14 的 SCScreenshotManager）。窗口截图即使被遮挡也能拿到内容。
public enum Capture {
    public static func displays() async throws -> [SCDisplay] {
        try await SCShareableContent.excludingDesktopWindows(false, onScreenWindowsOnly: true).displays
    }

    /// 截取第 index 个显示器（0 为主显示器）。
    public static func display(index: Int = 0, maxWidth: Int? = nil, showsCursor: Bool = true) async throws -> Shot {
        guard Permissions.screenRecording else { throw CUError.permission("录屏（屏幕录制）") }
        let content = try await SCShareableContent.excludingDesktopWindows(false, onScreenWindowsOnly: true)
        let main = CGMainDisplayID()
        let sorted = content.displays.sorted { a, b in
            if a.displayID == main { return true }
            if b.displayID == main { return false }
            return a.displayID < b.displayID
        }
        guard index >= 0, index < sorted.count else { throw CUError.notFound("第 \(index) 个显示器") }
        let d = sorted[index]
        let filter = SCContentFilter(display: d, excludingWindows: [])
        let bounds = CGDisplayBounds(d.displayID)
        return try await shoot(filter: filter, origin: bounds.origin, size: bounds.size, maxWidth: maxWidth,
                               showsCursor: showsCursor, source: "显示器 \(index)")
    }

    /// 截取指定窗口（CGWindowID）。
    public static func window(id: UInt32, maxWidth: Int? = nil) async throws -> Shot {
        guard Permissions.screenRecording else { throw CUError.permission("录屏（屏幕录制）") }
        let content = try await SCShareableContent.excludingDesktopWindows(false, onScreenWindowsOnly: false)
        guard let w = content.windows.first(where: { $0.windowID == id }) else { throw CUError.notFound("窗口 \(id)") }
        let filter = SCContentFilter(desktopIndependentWindow: w)
        let title = w.title ?? ""
        let app = w.owningApplication?.applicationName ?? ""
        return try await shoot(filter: filter, origin: w.frame.origin, size: w.frame.size, maxWidth: maxWidth,
                               showsCursor: false, source: "窗口 \(id)（\(app)\(title.isEmpty ? "" : " · " + title)）")
    }

    /// 截取某个 App 的主窗口。
    public static func app(_ app: NSRunningApplication, maxWidth: Int? = nil) async throws -> Shot {
        guard let w = Apps.mainWindow(pid: app.processIdentifier) else {
            throw CUError.notFound("“\(app.localizedName ?? "?")”的可见窗口")
        }
        return try await window(id: w.id, maxWidth: maxWidth)
    }

    static func shoot(filter: SCContentFilter, origin: CGPoint, size: CGSize, maxWidth: Int?, showsCursor: Bool,
                      source: String) async throws -> Shot {
        let scale = CGFloat(filter.pointPixelScale)
        var w = max(1, Int((size.width * scale).rounded()))
        var h = max(1, Int((size.height * scale).rounded()))
        if let mw = maxWidth, mw > 0, w > mw {
            h = max(1, Int((Double(h) * Double(mw) / Double(w)).rounded()))
            w = mw
        }
        let cfg = SCStreamConfiguration()
        cfg.width = w
        cfg.height = h
        cfg.showsCursor = showsCursor
        cfg.capturesAudio = false
        let img = try await SCScreenshotManager.captureImage(contentFilter: filter, configuration: cfg)
        return Shot(image: img, origin: origin, pointsPerPixel: size.width / CGFloat(img.width), source: source)
    }
}

/// 图像编码、裁剪与取色。
public enum ImageCodec {
    public static func png(_ img: CGImage) -> Data {
        let data = NSMutableData()
        guard let dest = CGImageDestinationCreateWithData(data as CFMutableData, UTType.png.identifier as CFString, 1, nil)
        else { return Data() }
        CGImageDestinationAddImage(dest, img, nil)
        CGImageDestinationFinalize(dest)
        return data as Data
    }

    public static func crop(_ img: CGImage, _ r: CGRect) -> CGImage? {
        let bounds = CGRect(x: 0, y: 0, width: img.width, height: img.height)
        let rr = r.integral.intersection(bounds)
        guard !rr.isEmpty else { return nil }
        return img.cropping(to: rr)
    }

    public static func scaled(_ img: CGImage, factor: CGFloat) -> CGImage? {
        let w = max(1, Int(CGFloat(img.width) * factor)), h = max(1, Int(CGFloat(img.height) * factor))
        guard let ctx = CGContext(data: nil, width: w, height: h, bitsPerComponent: 8, bytesPerRow: 0,
                                  space: CGColorSpaceCreateDeviceRGB(),
                                  bitmapInfo: CGImageAlphaInfo.premultipliedLast.rawValue)
        else { return nil }
        ctx.interpolationQuality = .high
        ctx.draw(img, in: CGRect(x: 0, y: 0, width: w, height: h))
        return ctx.makeImage()
    }

    /// 图像像素 (x, y)（左上角为原点）的 RGB。
    public static func pixel(_ img: CGImage, x: Int, y: Int) -> (r: Int, g: Int, b: Int)? {
        guard x >= 0, y >= 0, x < img.width, y < img.height else { return nil }
        var buf = [UInt8](repeating: 0, count: 4)
        guard let ctx = CGContext(data: &buf, width: 1, height: 1, bitsPerComponent: 8, bytesPerRow: 4,
                                  space: CGColorSpaceCreateDeviceRGB(),
                                  bitmapInfo: CGImageAlphaInfo.premultipliedLast.rawValue)
        else { return nil }
        // CGContext 的原点在左下角：把目标像素画到 (0,0)
        ctx.draw(img, in: CGRect(x: -x, y: -(img.height - 1 - y), width: img.width, height: img.height))
        return (Int(buf[0]), Int(buf[1]), Int(buf[2]))
    }
}
