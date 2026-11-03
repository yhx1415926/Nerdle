import CNerdle
import Foundation

/// 本地 Nerdle 工具：通过 CNerdle（C 核心的 macOS 接口）出题、判题、给出求解建议。
@MainActor
final class NerdleTools {
    struct Game {
        let len: Int
        let answer: UInt32
        var rows: [(String, String)] = []
        var over = false
        var won = false
    }

    let dataDir: String?
    var dicts: [Int: OpaquePointer] = [:]
    var books: [Int: OpaquePointer] = [:]
    var games: [String: Game] = [:]
    var nextGame = 1
    var rng: UInt64 = UInt64(Date().timeIntervalSince1970 * 1000)

    init(dataDir: String?) {
        self.dataDir = dataDir ?? NerdleTools.findDataDir()
    }

    static func findDataDir() -> String? {
        let fm = FileManager.default
        if let env = ProcessInfo.processInfo.environment["NERDLE_DATA"], fm.fileExists(atPath: env) { return env }
        var candidates: [String] = []
        if let exe = Bundle.main.executableURL?.resolvingSymlinksInPath() {
            var dir = exe.deletingLastPathComponent()
            for _ in 0..<6 {
                candidates.append(dir.appendingPathComponent("core/data").path)
                candidates.append(dir.appendingPathComponent("data").path)
                dir = dir.deletingLastPathComponent()
            }
        }
        if let support = fm.urls(for: .applicationSupportDirectory, in: .userDomainMask).first {
            candidates.append(support.appendingPathComponent("NerdleCU/data").path)
        }
        return candidates.first { fm.fileExists(atPath: $0 + "/README.md") }
    }

    func dict(_ len: Int) throws -> OpaquePointer {
        guard len >= Int(NB_MIN_LEN), len <= Int(NB_MAX_LEN) else { throw ToolError("长度应为 5–10") }
        if let d = dicts[len] { return d }
        guard let d = nb_dict_build(Int32(len), 0, 0) else { throw ToolError("无法生成题库") }
        dicts[len] = d
        if let dir = dataDir, let b = nb_book_load(dir + "/book\(len).bin", d) { books[len] = b }
        return d
    }

    func eq(_ d: OpaquePointer, _ i: UInt32) -> String {
        var buf = [CChar](repeating: 0, count: 16)
        nb_format_syms(nb_dict_syms(d, i), nb_dict_len(d), &buf)
        return String(cString: buf)
    }

    func parse(_ s: String, len: Int) throws -> [UInt8] {
        var syms = [UInt8](repeating: 0, count: Int(NB_MAX_LEN))
        let n = nb_parse_syms(s, &syms, NB_MAX_LEN)
        guard n == Int32(len) else { throw ToolError("“\(s)”应为 \(len) 个字符（数字、+ - * / 和一个 =）") }
        return Array(syms.prefix(len))
    }

    static func colors(_ fb: nb_fb, len: Int) -> (String, String) {
        var buf = [CChar](repeating: 0, count: 16)
        nb_fb_format(fb, Int32(len), &buf)
        let s = String(cString: buf)
        let emoji = s.map { $0 == "g" ? "🟩" : $0 == "p" ? "🟪" : "⬛" }.joined()
        return (s, emoji)
    }

    var tools: [Tool] {
        [
            Tool(name: "nerdle_new_game", title: "Nerdle 新游戏",
                 description: "在本地出一道 Nerdle 题（答案保密）。规则：长度 5–10（默认 10）、6 次机会、数字 0–9 与 + - * / 和一个 =，先乘除后加减，右边是非负整数，无前导零与单独的 0。",
                 properties: ["length": prop("integer", "等式长度", def: 10),
                              "daily": prop("boolean", "今日题（每天固定）", def: false),
                              "seed": prop("integer", "随机种子（可选，便于复现）")],
                 required: [], readOnly: false) { a in
                let len = a.int("length") ?? 10
                let d = try self.dict(len)
                let answer: UInt32
                if a.bool("daily") == true {
                    let c = Calendar.current.dateComponents([.year, .month, .day], from: Date())
                    answer = nb_pick_daily(d, Int32(c.year!), Int32(c.month!), Int32(c.day!))
                } else {
                    var r = a.int("seed").map { UInt64($0) } ?? self.rng
                    answer = nb_pick_random(d, &r, Int32(NB_DIFF_ANY))
                    self.rng = r
                }
                let id = "g\(self.nextGame)"
                self.nextGame += 1
                self.games[id] = Game(len: len, answer: answer)
                return [.text("新游戏 \(id)：\(len) 格，6 次机会。用 nerdle_guess 提交等式；反馈 g 绿（字符和位置都对）、p 紫（有但位置不对）、b 黑（没有）。")]
            },
            Tool(name: "nerdle_guess", title: "Nerdle 猜测",
                 description: "对本地游戏提交一个等式，返回反馈串与色块。交换律等价（如 20+10=30 对 10+20=30）也算猜中。",
                 properties: ["game_id": prop("string", "nerdle_new_game 返回的 id"), "equation": prop("string", "等式，如 12+34+5=51")],
                 required: ["game_id", "equation"], readOnly: false) { a in
                let id = try a.need("game_id")
                guard var g = self.games[id] else { throw ToolError("没有游戏 \(id)") }
                if g.over { throw ToolError("游戏 \(id) 已结束") }
                let d = try self.dict(g.len)
                var syms = try self.parse(try a.need("equation"), len: g.len)
                let e = nb_check(&syms, Int32(g.len), 0, nil, nil)
                if e != Int32(NB_OK) { throw ToolError("无效等式：\(String(cString: nb_strerror(e)))") }
                let fb = nb_feedback(&syms, nb_dict_syms(d, g.answer), Int32(g.len))
                let (s, emoji) = Self.colors(fb, len: g.len)
                let equivalent = nb_equivalent(&syms, nb_dict_syms(d, g.answer), Int32(g.len)) != 0
                let won = fb == nb_fb_win(Int32(g.len)) || equivalent
                let equation = try a.need("equation")
                g.rows.append((equation, s))
                g.won = won
                g.over = won || g.rows.count >= 6
                self.games[id] = g
                var text = "第 \(g.rows.count) 次：\(s)  \(emoji)"
                if won { text += "\n猜中了！共 \(g.rows.count) 次。" }
                else if g.over { text += "\n6 次用完。答案是 \(self.eq(d, g.answer))" }
                return [.text(text)]
            },
            Tool(name: "nerdle_suggest", title: "Nerdle 求解建议",
                 description: "根据已有的猜测与反馈（可来自任意 Nerdle 游戏），给出剩余候选数和下一步推荐（信息熵 / 期望步数）。",
                 properties: ["length": prop("integer", "等式长度（官方 Classic 为 8）", def: 10),
                              "history": [
                                  "type": "array", "description": "已有的 {guess, feedback}，feedback 用 g/p/b",
                                  "items": [
                                      "type": "object",
                                      "properties": ["guess": ["type": "string"], "feedback": ["type": "string"]],
                                      "required": ["guess", "feedback"],
                                  ] as [String: Any],
                              ] as [String: Any],
                              "strategy": prop("string", "策略", enumValues: ["expected", "entropy", "entropy-hard", "minimax",
                                                                             "freq", "lookahead"], def: "expected"),
                              "top": prop("integer", "返回前几个推荐", def: 5)],
                 required: [], readOnly: true) { a in
                let len = a.int("length") ?? 10
                let d = try self.dict(len)
                let sname = a.string("strategy") ?? "expected"
                let sv = nb_strategy_from_name(sname)
                guard sv >= 0 else { throw ToolError("未知策略 \(sname)") }
                var o = nb_solver_opts()
                nb_solver_opts_default(&o, Int32(len))
                if let b = self.books[len] {
                    o.book = b
                    o.book_moves = (sname == "expected" || sname == "lookahead") ? 1 : 0
                }
                guard let s = nb_solver_new(d, nb_strategy(rawValue: numericCast(sv)), &o) else { throw ToolError("无法创建求解器") }
                defer { nb_solver_free(s) }
                for item in a.array("history") ?? [] {
                    guard let h = item as? [String: Any], let gs = h["guess"] as? String, let fs = h["feedback"] as? String
                    else { throw ToolError("history 每项应为 {guess, feedback}") }
                    var syms = try self.parse(gs, len: len)
                    var fb: nb_fb = 0
                    guard nb_fb_parse(fs, Int32(len), &fb) == Int32(NB_OK) else { throw ToolError("反馈“\(fs)”应为 \(len) 个 g/p/b") }
                    nb_solver_apply_syms(s, &syms, fb)
                }
                var ids: UnsafePointer<UInt32>?
                let n = nb_solver_candidates(s, &ids)
                if n == 0 { return [.text("没有与这些反馈一致的等式：请检查猜测与颜色是否录入正确。")] }
                var lines = [String(format: "剩余候选 %u 个（%.2f bit）", n, log2(Double(n)))]
                if n <= 8, let ids = ids {
                    lines.append("候选：" + (0..<Int(n)).map { self.eq(d, ids[$0]) }.joined(separator: "、"))
                }
                let pick = nb_solver_choose(s)
                if pick != UInt32.max { lines.append("推荐下一步：\(self.eq(d, pick))") }
                let k = max(1, min(20, a.int("top") ?? 5))
                var sug = [nb_suggestion](repeating: nb_suggestion(), count: k)
                let m = Int(nb_solver_suggest(s, &sug, Int32(k)))
                if m > 0 { lines.append("猜测          信息量  猜中率  期望步数  最大桶") }
                for i in 0..<m {
                    let x = sug[i]
                    lines.append(String(format: "%-12@ %6.2f  %5.1f%%  %7.3f  %6u%@", self.eq(d, x.guess), x.stats.entropy,
                                        100 * x.stats.p_win, x.stats.expected_guesses, x.stats.max_bucket,
                                        x.is_candidate != 0 ? "  (候选)" : ""))
                }
                return [.text(lines.joined(separator: "\n"))]
            },
        ]
    }
}
