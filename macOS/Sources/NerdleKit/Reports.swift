import Foundation

public struct SavedMetric: Identifiable, Sendable {
    public var id: String { title + String(book) }
    public var title: String
    public var book: Bool
    public var games: Int
    public var average: Double
    public var worst: Int
    public var failures: Int
}
public struct LearningSummary: Sendable {
    public var length: Int
    public var valueAverage: Double?
    public var valueBaseline: Double?
    public var policyAverage: Double?
    public var policyBaseline: Double?
    public var neuralGames: Int?
    public var neuralRate: Double?
    public var curvePoints: [(Double,Double)]
    public var metrics: [SavedMetric]
    public var trainingInterrupted: Bool
}
public enum ReportStore {
    public static var directory: URL {
        let bundled = Bundle.main.bundleURL.appendingPathComponent("Contents/Resources/Reports")
        if FileManager.default.fileExists(atPath:bundled.path) { return bundled }
        return NerdleEngine.dataDirectory().deletingLastPathComponent().deletingLastPathComponent().appendingPathComponent("docs/data")
    }
    private static func json(_ name: String) -> [String:Any] {
        guard let data = try? Data(contentsOf:directory.appendingPathComponent(name)),let object = try? JSONSerialization.jsonObject(with:data) as? [String:Any] else { return [:] };return object
    }
    public static func summary(length: Int) -> LearningSummary {
        let value = json("ml2_value\(length).json"),policy = json("ml3_policy\(length).json"),neural = json("ml4_neural\(length).json"),curve = json("ml1_curve\(length).json")
        let validation = neural["imitation_eval"] as? [String:Any] ?? [:]
        let rounds = curve["rounds"] as? [[String:Any]] ?? []
        let chosen = (rounds.min { (($0["bench"] as? [String:Any])?["avg"] as? Double ?? .infinity) < (($1["bench"] as? [String:Any])?["avg"] as? Double ?? .infinity) }?["curve"] as? [String:[Double]]) ?? [:]
        let raw = json("ml_bench\(length).json")["results"] as? [[String:Any]] ?? []
        let metrics = raw.compactMap { r -> SavedMetric? in
            guard let title = r["title"] as? String,let average = r["avg"] as? Double else { return nil }
            return SavedMetric(title:title,book:r["book_moves"] as? Bool ?? false,games:r["games"] as? Int ?? 0,average:average,worst:r["worst"] as? Int ?? 0,failures:r["fails"] as? Int ?? 0)
        }
        let x = chosen["x"] ?? [],y = chosen["y"] ?? []
        return LearningSummary(length:length,valueAverage:value["best_avg"] as? Double,valueBaseline:(value["baseline"] as? [String:Any])?["avg"] as? Double,policyAverage:policy["best_avg"] as? Double,policyBaseline:(policy["baseline"] as? [String:Any])?["avg"] as? Double,neuralGames:validation["games"] as? Int,neuralRate:validation["solve_rate_6"] as? Double,curvePoints:Array(zip(x,y)),metrics:metrics,trainingInterrupted:json("training_status.json")["state"] as? String == "interrupted")
    }
}

public enum ProLink {
    // Protocol verified against the official creator on 2026-11-03.
    // Constructing a request performs no networking; send only from the explicit UI action.
    public static func request(equation: String) throws -> URLRequest {
        let text = NerdleEngine.ascii(try NerdleEngine.symbols(equation))
        var components = URLComponents(string:"https://api.nerdlegame.com/encode/encodeSolution")!
        components.percentEncodedQuery = "solution=" + (text + "|2").addingPercentEncoding(withAllowedCharacters:.alphanumerics)!
        var request = URLRequest(url:components.url!);request.timeoutInterval = 15;return request
    }
    public static func url(response: Data) throws -> URL {
        guard let code = String(data:response,encoding:.utf8)?.trimmingCharacters(in:.whitespacesAndNewlines), !code.isEmpty,code.count < 512,code.unicodeScalars.allSatisfy({ CharacterSet.alphanumerics.union(CharacterSet(charactersIn:"-_")).contains($0) }) else { throw NerdleError("官方服务返回的题码格式无法识别。") }
        var parts = URLComponents();parts.scheme = "https";parts.host = "pro.nerdlegame.com";parts.path = "/\(code)/6/EOCFd²³"
        guard let result = parts.url else { throw NerdleError("无法生成官方链接。") };return result
    }
    public static func generate(equation: String) async throws -> URL {
        let (data,response) = try await URLSession.shared.data(for:request(equation:equation))
        guard let http = response as? HTTPURLResponse,(200...299).contains(http.statusCode) else { throw NerdleError("官方出题服务暂时不可用，请稍后再试。") };return try url(response:data)
    }
}
