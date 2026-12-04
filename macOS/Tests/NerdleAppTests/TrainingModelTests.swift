import XCTest
@testable import NerdleApp
import NerdleKit

@MainActor final class TrainingModelTests: XCTestCase {
    private func defaults() -> UserDefaults {
        let name = "NerdleTrainingTests.\(UUID().uuidString)"
        let d = UserDefaults(suiteName:name)!;d.removePersistentDomain(forName:name)
        addTeardownBlock { d.removePersistentDomain(forName:name) };return d
    }
    private func storage() -> URL {
        let url = FileManager.default.temporaryDirectory.appendingPathComponent("nerdle-learners-\(UUID().uuidString)")
        addTeardownBlock { try? FileManager.default.removeItem(at:url) };return url
    }
    private func episode(_ n: Int) -> TrainingEpisode {
        TrainingEpisode(episode:n,length:5,answer:"1+2=3",rows:[FeedbackRow(equation:"2+1=3",colors:[1,2,1,2,2]),FeedbackRow(equation:"1+2=3",colors:[2,2,2,2,2])],steps:[],won:true,totalReturn:8)
    }

    func testPlayerTypesCharactersThenRevealsRows() {
        var p = EpisodePlayer(episode:episode(1))
        XCTAssertEqual(p.draft,"");XCTAssertTrue(p.rows.isEmpty)
        for _ in 0..<4 { XCTAssertEqual(p.tick(),.character) }
        XCTAssertEqual(p.draft,"2+1=");XCTAssertEqual(p.tick(),.row,"The fifth character completes the row")
        XCTAssertEqual(p.draft,"2+1=3");XCTAssertTrue(p.rows.isEmpty,"Colours appear only after the row pause")
        p.tick();XCTAssertEqual(p.rows.count,1);XCTAssertEqual(p.draft,"")
        for _ in 0..<6 { p.tick() }
        XCTAssertTrue(p.finished);XCTAssertEqual(p.rows.count,2);XCTAssertEqual(p.tick(),.none)
        var q = EpisodePlayer(episode:episode(2));q.finish();XCTAssertTrue(q.finished)
    }

    func testCoresDefaultToTwoAndPersist() {
        let d = defaults(),s = storage()
        let m = TrainingModel(defaults:d,storage:s)
        XCTAssertEqual(m.cores,min(2,LearningEngine.processorCount));XCTAssertEqual(m.engine.threads,m.cores)
        m.cores = 1;XCTAssertEqual(m.engine.threads,1)
        m.cores = 10_000;XCTAssertEqual(m.cores,LearningEngine.processorCount,"Clamped to the machine")
        m.cores = 1
        XCTAssertEqual(TrainingModel(defaults:d,storage:s).cores,1)
        XCTAssertEqual(m.records.map(\.config.algorithm),LearnAlgorithm.allCases,"Four built-in learners on first launch")
    }

    func testSpaceAdvancesOnlyAfterPlaybackAndFetchesNewestGame() async throws {
        let d = defaults(),s = storage()
        d.set(5,forKey:"trainingLength")
        let m = TrainingModel(defaults:d,storage:s)
        m.characterDelay = 5;m.rowDelay = 5   // first replay stays in progress
        await m.restore()
        let id = try XCTUnwrap(m.selected)
        XCTAssertNil(m.player,"Nothing to replay before training")
        m.toggle(id)
        var deadline = Date().addingTimeInterval(20)
        while m.player == nil,Date() < deadline { m.playLatest();try await Task.sleep(nanoseconds:20_000_000) }
        let first = try XCTUnwrap(m.player).episode.episode
        XCTAssertEqual(m.player?.finished,false)
        m.characterDelay = 0.001;m.rowDelay = 0.001
        m.advance()   // while playing: skip to the end, same game
        XCTAssertEqual(m.player?.episode.episode,first);XCTAssertEqual(m.player?.finished,true)
        try await Task.sleep(nanoseconds:300_000_000)
        m.advance()   // finished: newest training game
        deadline = Date().addingTimeInterval(5)
        while m.player == nil,Date() < deadline { try await Task.sleep(nanoseconds:10_000_000) }
        XCTAssertGreaterThan(try XCTUnwrap(m.player).episode.episode,first)
        m.toggle(id);m.saveAll()
        XCTAssertTrue(FileManager.default.fileExists(atPath:s.appendingPathComponent("\(id.uuidString).nblrn").path))
    }

    func testCustomLearnerStartsFromZeroAndCanBeDeleted() async {
        let m = TrainingModel(defaults:defaults(),storage:storage())
        await m.restore()
        var c = LearnerConfig.preset(.reinforce,length:5);c.rewardInfo = 1;c.hidden = 0
        await m.add(name:"我的规则",config:c)
        let r = m.records.last!
        XCTAssertEqual(r.name,"我的规则");XCTAssertFalse(r.builtin);XCTAssertEqual(m.selected,r.id)
        XCTAssertEqual(m.stats[r.id]?.episodes,0)
        c.features = 0;await m.add(name:"bad",config:c);XCTAssertFalse(m.note.isEmpty)
        m.delete(r.id);XCTAssertFalse(m.records.contains { $0.id == r.id })
    }

    /// Plays a fresh official Pro puzzle in Chrome. Opt-in: NERDLE_LIVE_WEB=1 swift test --filter testLiveWebsite
    func testLiveWebsiteDemo() async throws {
        try XCTSkipUnless(ProcessInfo.processInfo.environment["NERDLE_LIVE_WEB"] == "1")
        let app = AppModel(defaults:defaults()),training = TrainingModel(defaults:defaults(),storage:storage()),web = WebDemoModel()
        web.freshLength = Int(ProcessInfo.processInfo.environment["NERDLE_LIVE_LEN"] ?? "8") ?? 8;web.keyDelay = 0.15
        web.start(engine:app.engine,training:training)
        let deadline = Date().addingTimeInterval(180)
        while web.running,Date() < deadline { try await Task.sleep(nanoseconds:200_000_000) }
        print(web.log.map(\.text).joined(separator:"\n"))
        XCTAssertEqual(web.board?.won,true)
    }
}
