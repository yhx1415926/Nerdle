import ComputerUse
import CoreGraphics
import XCTest

final class ComputerUseTests: XCTestCase {
    func testParseCombo() throws {
        let (k1, f1) = try Input.parseCombo("cmd+shift+t")
        XCTAssertTrue(f1.contains(.maskCommand))
        XCTAssertTrue(f1.contains(.maskShift))
        XCTAssertGreaterThanOrEqual(Int(k1), 0)
        let (k2, f2) = try Input.parseCombo("return")
        XCTAssertTrue(f2.isEmpty)
        XCTAssertEqual(Int(k2), 36)  // kVK_Return
        XCTAssertNoThrow(try Input.parseCombo("ctrl+alt+="))
        XCTAssertThrowsError(try Input.parseCombo("hyper+x"))
        XCTAssertThrowsError(try Input.parseCombo("cmd+nosuchkey"))
    }

    func testShotMapping() {
        let ctx = CGContext(data: nil, width: 100, height: 50, bitsPerComponent: 8, bytesPerRow: 0,
                            space: CGColorSpaceCreateDeviceRGB(), bitmapInfo: CGImageAlphaInfo.premultipliedLast.rawValue)!
        ctx.setFillColor(CGColor(red: 1, green: 0, blue: 0, alpha: 1))
        ctx.fill(CGRect(x: 0, y: 0, width: 50, height: 50))  // 左半边红色（CG 坐标原点在左下）
        let img = ctx.makeImage()!
        let shot = Shot(image: img, origin: CGPoint(x: 200, y: 100), pointsPerPixel: 0.5, source: "测试")
        XCTAssertEqual(shot.toScreen(CGPoint(x: 10, y: 20)), CGPoint(x: 205, y: 110))
        XCTAssertEqual(shot.toImage(CGPoint(x: 205, y: 110)), CGPoint(x: 10, y: 20))
        let left = ImageCodec.pixel(img, x: 10, y: 10), right = ImageCodec.pixel(img, x: 90, y: 10)
        XCTAssertEqual(left?.r, 255)
        XCTAssertEqual(right?.r, 0)
        XCTAssertFalse(shot.png().isEmpty)
        XCTAssertEqual(ImageCodec.crop(img, CGRect(x: 0, y: 0, width: 30, height: 20))?.width, 30)
    }

    func testBlockedApps() {
        XCTAssertTrue(Approvals.blocked.contains("com.apple.Terminal"))
        XCTAssertTrue(Approvals.blocked.contains("com.googlecode.iterm2"))
        XCTAssertFalse(Approvals.blocked.contains("com.apple.TextEdit"))
    }

    func testRunningApps() {
        XCTAssertFalse(Apps.running().isEmpty)
    }
}
