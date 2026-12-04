import SwiftUI
import AppKit
import NerdleKit

struct LearnerRecord: Codable, Identifiable, Equatable {
    var id: UUID = UUID()
    var name: String
    var config: LearnerConfig
    var builtin: Bool
}

/// Human-speed replay of one finished training game: characters are typed one by one,
/// then the row's colours are revealed. Pure value type so the timing logic is testable.
struct EpisodePlayer: Equatable {
    enum Pause { case character, row, none }
    var episode: TrainingEpisode
    var shownRows = 0
    var typed = 0
    var finished: Bool { shownRows >= episode.rows.count }
    var rows: [FeedbackRow] { Array(episode.rows.prefix(shownRows)) }
    var draft: String { finished ? "" : String(episode.rows[shownRows].equation.prefix(typed)) }
    var currentStep: Int? { finished ? nil : shownRows }
    @discardableResult mutating func tick() -> Pause {
        guard !finished else { return .none }
        if typed < episode.length { typed += 1; return typed == episode.length ? .row : .character }
        shownRows += 1; typed = 0
        return finished ? .none : .character
    }
    mutating func finish() { shownRows = episode.rows.count; typed = 0 }
}

@MainActor final class TrainingModel: ObservableObject {
    let engine: LearningEngine
    @Published private(set) var records: [LearnerRecord] = []
    @Published private(set) var stats: [UUID:LearnerStats] = [:]
    @Published private(set) var curves: [UUID:[LearnPoint]] = [:]
    @Published var selected: UUID? { didSet { if selected != oldValue { defaults.set(selected?.uuidString,forKey:"trainingSelected");playLatest() } } }
    @Published var cores: Int { didSet { let c = Self.clampCores(cores);if c != cores { cores = c;return };engine.setThreads(cores);defaults.set(cores,forKey:"trainingCores") } }
    @Published var presetLength = 8 { didSet { defaults.set(presetLength,forKey:"trainingLength") } }
    @Published private(set) var player: EpisodePlayer?
    @Published private(set) var ready = false
    @Published var note = ""
    @Published var editor: LearnerRecord?
    var visible = false { didSet { if visible != oldValue { visible ? startPolling() : stopPolling() } } }
    /// Seconds between typed characters and after a row; tests shorten them.
    var characterDelay = 0.16, rowDelay = 0.75
    private var ids: [UUID:Int] = [:]
    private var poll: Task<Void,Never>?
    private var autosave: Task<Void,Never>?
    private var playTask: Task<Void,Never>?
    private let defaults: UserDefaults
    let storage: URL
    nonisolated static let defaultCores = 2

    static func clampCores(_ n: Int) -> Int { min(max(1,n),LearningEngine.processorCount) }

    init(defaults: UserDefaults = .standard, storage: URL? = nil) {
        self.defaults = defaults
        self.storage = storage ?? FileManager.default.urls(for:.applicationSupportDirectory,in:.userDomainMask)[0].appendingPathComponent("Nerdle/learners",isDirectory:true)
        let saved = defaults.object(forKey:"trainingCores") == nil ? Self.defaultCores : defaults.integer(forKey:"trainingCores")
        let c = Self.clampCores(saved)
        cores = c
        engine = LearningEngine(threads:c)
        let length = defaults.integer(forKey:"trainingLength")
        presetLength = (5...8).contains(length) ? length : 8
        if let data = defaults.data(forKey:"learners"),let list = try? JSONDecoder().decode([LearnerRecord].self,from:data) { records = list }
        else { records = LearnAlgorithm.allCases.map { LearnerRecord(name:$0.title,config:.preset($0,length:presetLength),builtin:true) } }
        let restoredSelection = defaults.string(forKey:"trainingSelected").flatMap(UUID.init)
        selected = records.contains { $0.id == restoredSelection } ? restoredSelection : records.first?.id
        NotificationCenter.default.addObserver(forName:NSApplication.willTerminateNotification,object:nil,queue:.main) { [weak self] _ in
            MainActor.assumeIsolated { self?.saveAll() }
        }
    }

    /// Recreate every learner in the pool (from saved weights when present). Training stays paused.
    func restore() async {
        guard !ready else { return }
        try? FileManager.default.createDirectory(at:storage,withIntermediateDirectories:true)
        for record in records {
            let file = weights(record.id)
            do {
                if FileManager.default.fileExists(atPath:file.path),let (id,_) = try? await engine.load(file,name:record.name) { ids[record.id] = id }
                else { ids[record.id] = try await engine.add(record.config,name:record.name) }
            } catch { note = error.localizedDescription }
        }
        ready = true
        refresh(curvesToo:true)
        autosave = Task { [weak self] in
            while !Task.isCancelled {
                try? await Task.sleep(nanoseconds:60_000_000_000)
                self?.saveAll(runningOnly:true)
            }
        }
        if player == nil { playLatest() }
    }

    private func persistRecords() { defaults.set(try? JSONEncoder().encode(records),forKey:"learners") }
    private func weights(_ id: UUID) -> URL { storage.appendingPathComponent("\(id.uuidString).nblrn") }
    func record(_ id: UUID?) -> LearnerRecord? { records.first { $0.id == id } }
    func isRunning(_ id: UUID) -> Bool { stats[id]?.running ?? false }
    var anyRunning: Bool { records.contains { isRunning($0.id) } }

    func saveAll(runningOnly: Bool = false) {
        for r in records { if let id = ids[r.id],!runningOnly || isRunning(r.id) { engine.save(id,to:weights(r.id)) } }
    }

    func toggle(_ id: UUID) {
        guard let native = ids[id] else { return }
        let on = !isRunning(id)
        engine.run(native,on)
        if !on { engine.save(native,to:weights(id)) }
        refresh()
    }
    func setAll(_ on: Bool) {
        for r in records { if let native = ids[r.id] { engine.run(native,on);if !on { engine.save(native,to:weights(r.id)) } } }
        refresh()
    }
    func reset(_ id: UUID) {
        guard let native = ids[id] else { return }
        engine.reset(native);try? FileManager.default.removeItem(at:weights(id))
        if selected == id { player = nil;playTask?.cancel() }
        refresh(curvesToo:true)
    }
    func delete(_ id: UUID) {
        if let native = ids[id] { engine.remove(native) }
        ids[id] = nil;stats[id] = nil;curves[id] = nil
        try? FileManager.default.removeItem(at:weights(id))
        records.removeAll { $0.id == id };persistRecords()
        if selected == id { selected = records.first?.id }
    }
    /// Add a learner that starts from zero with the given rules.
    func add(name: String, config: LearnerConfig, builtin: Bool = false) async {
        guard let valid = config.validated() else { note = "学习规则无效：至少选择一个特征。";return }
        let trimmed = name.trimmingCharacters(in:.whitespacesAndNewlines)
        let record = LearnerRecord(name:trimmed.isEmpty ? "自定义 · \(valid.algorithm.title)" : trimmed,config:valid,builtin:builtin)
        do {
            ids[record.id] = try await engine.add(valid,name:record.name)
            records.append(record);persistRecords();selected = record.id;refresh(curvesToo:true)
        } catch { note = error.localizedDescription }
    }
    func addPresets() async {
        for a in LearnAlgorithm.allCases { await add(name:"\(a.title) · \(presetLength) 格",config:.preset(a,length:presetLength),builtin:true) }
    }
    func newCustom() {
        editor = LearnerRecord(name:"",config:.preset(.reinforce,length:presetLength),builtin:false)
    }

    func refresh(curvesToo: Bool = false) {
        for r in records {
            guard let id = ids[r.id] else { continue }
            if let s = engine.stats(id),stats[r.id] != s { stats[r.id] = s }
            if curvesToo { let c = engine.curve(id,points:160);if curves[r.id] != c { curves[r.id] = c } }
        }
    }
    private func startPolling() {
        poll?.cancel()
        poll = Task { [weak self] in
            var tick = 0
            while !Task.isCancelled {
                guard let self else { return }
                self.refresh(curvesToo:tick % 4 == 0)
                if self.player == nil { self.playLatest() }
                tick += 1
                try? await Task.sleep(nanoseconds:500_000_000)
            }
        }
    }
    private func stopPolling() { poll?.cancel();poll = nil }

    /// Greedy next guess from a learner (used by the website demo).
    func suggest(_ id: UUID,rows: [FeedbackRow]) -> String? {
        guard let native = ids[id] else { return nil }
        return engine.suggest(native,rows:rows,seed:UInt64(rows.count+1))
    }

    // MARK: playback

    /// Space / →: while playing, jump to the end of this game; once finished, play the newest training game.
    func advance() {
        if let player,!player.finished { self.player?.finish();playTask?.cancel();return }
        playLatest()
    }
    func playLatest() {
        playTask?.cancel()
        guard let selected,let id = ids[selected],let episode = engine.latest(id) else { player = nil;return }
        play(episode)
    }
    func play(_ episode: TrainingEpisode) {
        playTask?.cancel()
        player = EpisodePlayer(episode:episode)
        let character = characterDelay,row = rowDelay
        playTask = Task { [weak self] in
            while !Task.isCancelled {
                guard let self,var p = self.player,!p.finished,p.episode == episode else { return }
                let pause = p.tick()
                self.player = p
                if pause == .none { return }
                try? await Task.sleep(nanoseconds:UInt64((pause == .row ? row : character)*1_000_000_000))
            }
        }
    }
}
