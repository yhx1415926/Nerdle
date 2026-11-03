import Foundation

public struct ToolError: Error {
    public let message: String
    public init(_ m: String) { message = m }
}

/// 工具返回的内容块：文字或图片（base64 PNG）。
public enum Content {
    case text(String)
    case image(Data)

    var json: [String: Any] {
        switch self {
        case .text(let s): return ["type": "text", "text": s]
        case .image(let d): return ["type": "image", "data": d.base64EncodedString(), "mimeType": "image/png"]
        }
    }
}

/// 工具参数的便捷读取。
public struct Args {
    let raw: [String: Any]
    public init(_ raw: [String: Any]) { self.raw = raw }

    public func string(_ k: String) -> String? { raw[k] as? String }
    public func bool(_ k: String) -> Bool? { (raw[k] as? NSNumber)?.boolValue ?? (raw[k] as? Bool) }
    public func double(_ k: String) -> Double? {
        if let n = raw[k] as? NSNumber { return n.doubleValue }
        if let s = raw[k] as? String { return Double(s) }
        return nil
    }
    public func int(_ k: String) -> Int? { double(k).map { Int($0) } }
    public func array(_ k: String) -> [Any]? { raw[k] as? [Any] }

    public func need(_ k: String) throws -> String {
        guard let v = string(k), !v.isEmpty else { throw ToolError("缺少参数 \(k)") }
        return v
    }
    public func needDouble(_ k: String) throws -> Double {
        guard let v = double(k) else { throw ToolError("缺少数值参数 \(k)") }
        return v
    }
}

/// 一个 MCP 工具：名称、说明、输入 JSON Schema 与实现。
public struct Tool {
    public let name: String
    public let title: String
    public let description: String
    public let properties: [String: Any]
    public let required: [String]
    public let readOnly: Bool
    public let run: @MainActor (Args) async throws -> [Content]

    var json: [String: Any] {
        [
            "name": name,
            "title": title,
            "description": description,
            "inputSchema": ["type": "object", "properties": properties, "required": required] as [String: Any],
            "annotations": ["title": title, "readOnlyHint": readOnly, "destructiveHint": false,
                            "openWorldHint": !readOnly] as [String: Any],
        ]
    }
}

func prop(_ type: String, _ desc: String, enumValues: [String]? = nil, def: Any? = nil) -> [String: Any] {
    var p: [String: Any] = ["type": type, "description": desc]
    if let e = enumValues { p["enum"] = e }
    if let d = def { p["default"] = d }
    return p
}
