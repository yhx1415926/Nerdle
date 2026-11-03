import CoreGraphics
import Foundation
import Vision

public struct TextBox: Codable {
    public let text: String
    public let confidence: Float
    public let rect: CGRect  // 图像像素坐标，左上角为原点
}

/// 文字识别（Vision，支持中英文）。
public enum OCR {
    public static func recognize(_ img: CGImage, languages: [String] = ["zh-Hans", "en-US"],
                                 fast: Bool = false) throws -> [TextBox] {
        let req = VNRecognizeTextRequest()
        req.recognitionLevel = fast ? .fast : .accurate
        req.recognitionLanguages = languages
        req.usesLanguageCorrection = true
        let handler = VNImageRequestHandler(cgImage: img, options: [:])
        try handler.perform([req])
        let w = CGFloat(img.width), h = CGFloat(img.height)
        var out: [TextBox] = []
        for obs in req.results ?? [] {
            guard let c = obs.topCandidates(1).first else { continue }
            let bb = obs.boundingBox  // 归一化，左下角为原点
            let r = CGRect(x: bb.minX * w, y: (1 - bb.maxY) * h, width: bb.width * w, height: bb.height * h)
            out.append(TextBox(text: c.string, confidence: c.confidence, rect: r))
        }
        return out.sorted { a, b in
            abs(a.rect.midY - b.rect.midY) > min(a.rect.height, b.rect.height) / 2 ? a.rect.midY < b.rect.midY
                : a.rect.minX < b.rect.minX
        }
    }
}
