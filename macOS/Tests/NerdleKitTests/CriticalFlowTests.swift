import XCTest
@testable import NerdleKit

final class CriticalFlowTests: XCTestCase {
    func testSymbolsAndShare() async throws {
        XCTAssertEqual(try NerdleEngine.ascii(NerdleEngine.symbols("2×2=4")),"2*2=4")
        XCTAssertThrowsError(try NerdleEngine.symbols("1+2=4"))
        let engine = NerdleEngine()
        let puzzle = try await engine.custom("1+2=3")
        let imported = try await engine.imported(puzzle.shareCode)
        XCTAssertEqual(puzzle.answer,imported.answer)
        let first = try await engine.daily(length:5)
        let second = try await engine.daily(length:5)
        XCTAssertEqual(first.answer,second.answer)
    }
    func testGameDoesNotConsumeInvalidGuessAndAcceptsEquivalentWin() async throws {
        let engine = NerdleEngine()
        let game = GameSession(puzzle:try await engine.custom("1+2=3"))
        do { _ = try await engine.submit(game,equation:"1+2=4");XCTFail("invalid equation accepted") } catch {}
        XCTAssertTrue(game.rows.isEmpty)
        let won = try await engine.submit(game,equation:"2+1=3")
        XCTAssertEqual(won.status,.won);XCTAssertTrue(won.equivalentWin);XCTAssertEqual(won.rows.count,1)
        // Equivalent victory keeps the actual positional feedback from the shared core.
        XCTAssertEqual(won.rows[0].colors,[1,2,1,2,2])
        let restored = try JSONDecoder().decode(GameSession.self,from:JSONEncoder().encode(won))
        XCTAssertEqual(restored.puzzle.shareCode,won.puzzle.shareCode)
    }
    func testAssistantRollbackUndoAndCompletion() async throws {
        let engine = NerdleEngine()
        let start = try await engine.assistant(length:5,strategy:.expected,commutative:true)
        do { _ = try await engine.feedback(token:start.token,equation:"1+2=3",colors:[0,0,0,0,0]);XCTFail("contradiction accepted") } catch {}
        let won = try await engine.feedback(token:start.token,equation:"1+2=3",colors:[2,2,2,2,2])
        XCTAssertTrue(won.solved);XCTAssertEqual(won.rows.count,1)
        let (undone, draft) = try await engine.undo(token:start.token)
        XCTAssertEqual(undone.candidates,start.candidates);XCTAssertFalse(undone.solved);XCTAssertEqual(draft?.equation,"1+2=3")
        XCTAssertEqual(draft?.colors,[2,2,2,2,2]);await engine.close(start.token)
    }
    func testOneSmallReplayHasConsistentInformation() async throws {
        let engine = NerdleEngine()
        var demo = try await engine.demo(puzzle:engine.custom("1+2=3"),strategy:.expected)
        for _ in 0..<6 { if demo.done { break };demo = try await engine.step(token:demo.token) }
        XCTAssertTrue(demo.won)
        XCTAssertEqual(demo.moves.last?.after,1)
        XCTAssertTrue(demo.moves.allSatisfy { $0.after > 0 && $0.after <= $0.before && $0.actualInformation.isFinite })
        let data = try JSONEncoder().encode(demo)
        let replay = try JSONDecoder().decode(DemoSnapshot.self,from:data)
        XCTAssertEqual(replay.moves.count,demo.moves.count);await engine.close(demo.token)
    }
    func testBenchmarkHonorsCancellationBeforeGames() async throws {
        let engine = NerdleEngine()
        let task = Task { try await engine.benchmark(length:5,count:2,strategies:[.expected],commutative:true,progress:{ _ in }) }
        task.cancel()
        do { _ = try await task.value;XCTFail("cancel ignored") } catch is CancellationError {} catch { XCTFail("wrong error: \(error)") }
    }
    func testOfficialLinkEncodingWithoutNetwork() throws {
        let request = try ProLink.request(equation:"1+2=3")
        XCTAssertTrue(request.url!.absoluteString.contains("1%2B2%3D3%7C2"))
        XCTAssertEqual(request.url!.host,"api.nerdlegame.com")
        let url = try ProLink.url(response:Data("test-code_42".utf8))
        XCTAssertEqual(url.host,"pro.nerdlegame.com")
        XCTAssertTrue(url.path.hasSuffix("/6/EOCFd²³"))
        XCTAssertThrowsError(try ProLink.url(response:Data("<html>error</html>".utf8)))
    }
    func testRestorationRecomputesDerivedStateAndPreservesIdentity() async throws {
        let engine = NerdleEngine()
        var game = GameSession(puzzle:try await engine.custom("1+2=3"))
        let row = FeedbackRow(equation:"2+1=3",colors:[9])
        game.rows = [row]
        game.puzzle.shareCode = "damaged"
        game.usedHint = true
        let restored = try NerdleEngine.restored(game)
        XCTAssertEqual(restored.puzzle.id,game.puzzle.id)
        XCTAssertEqual(restored.rows[0].id,row.id)
        XCTAssertEqual(restored.rows[0].colors,[1,2,1,2,2])
        XCTAssertEqual(restored.status,.won)
        XCTAssertTrue(restored.equivalentWin)
        XCTAssertTrue(restored.usedHint)
        let imported = try await engine.imported(restored.puzzle.shareCode)
        XCTAssertEqual(imported.answer,game.puzzle.answer)
        do { _ = try await engine.hint(game,strategy:.expected);XCTFail("hint offered after a restored win") } catch {}
    }
    func testRestorationRejectsUnsafeLengthsAndImpossibleHistory() async throws {
        let engine = NerdleEngine()
        let original = GameSession(puzzle:try await engine.custom("1+2=3"))
        var damaged = original
        damaged.puzzle.length = 10
        XCTAssertThrowsError(try NerdleEngine.restored(damaged))
        do { _ = try await engine.submit(damaged,equation:"12+34+5=51");XCTFail("mismatched answer length accepted") } catch {}
        do { _ = try await engine.demo(puzzle:damaged.puzzle,strategy:.expected);XCTFail("invalid demo accepted") } catch {}
        damaged.puzzle.length = Int.max
        XCTAssertThrowsError(try NerdleEngine.restored(damaged))
        damaged = original
        damaged.rows = [FeedbackRow(equation:"1+2=4",colors:[])]
        XCTAssertThrowsError(try NerdleEngine.restored(damaged))
        damaged.rows = [FeedbackRow(equation:"1+2=3",colors:[]),FeedbackRow(equation:"2*2=4",colors:[])]
        XCTAssertThrowsError(try NerdleEngine.restored(damaged))
        damaged.rows = Array(repeating:FeedbackRow(equation:"2*2=4",colors:[]),count:7)
        XCTAssertThrowsError(try NerdleEngine.restored(damaged))
    }
    func testSubmissionRepairsStaleSavedStatusAndFeedback() async throws {
        let engine = NerdleEngine()
        var game = GameSession(puzzle:try await engine.custom("1+2=3",commutative:false))
        game.status = .lost
        game.equivalentWin = true
        game.rows = [FeedbackRow(equation:"2*2=4",colors:[2,2,2,2,2])]
        let updated = try await engine.submit(game,equation:"1+2=3")
        XCTAssertEqual(updated.status,.won)
        XCTAssertFalse(updated.equivalentWin)
        XCTAssertEqual(updated.rows.count,2)
        XCTAssertEqual(updated.rows[0].colors,[0,0,2,2,0])
    }
    /// 演示先给出这一步，建议随后在后台补上；补上的建议必须和同一局面下同步计算的结果完全一致。
    func testDeferredDemoSuggestionsMatchSynchronousAdvice() async throws {
        let engine = NerdleEngine()
        for strategy in [Strategy.expected,.entropy,.minimax,.lookahead,.frequency] {
            for commutative in [true,false] {
                var puzzle = try await engine.custom("4*9=36");puzzle.commutative = commutative
                let demo = try await engine.demo(puzzle:puzzle,strategy:strategy)
                var snapshot = demo
                while !snapshot.done { snapshot = try await engine.step(token:demo.token) }
                let truthEngine = NerdleEngine()
                var assist = try await truthEngine.assistant(length:6,strategy:strategy,commutative:commutative)
                for move in snapshot.moves {
                    let filled = try await engine.demoSuggestions(token:demo.token,move:move.id)
                    XCTAssertEqual(filled?.map(\.equation),assist.suggestions.map(\.equation),"\(strategy) \(commutative) 第 \(move.id) 步")
                    XCTAssertEqual(filled?.map(\.expected),assist.suggestions.map(\.expected))
                    XCTAssertEqual(move.row.equation,assist.recommended,"\(strategy) \(commutative) 第 \(move.id) 步的选择")
                    if move.row.colors.allSatisfy({ $0 == 2 }) || move.id == snapshot.moves.count { break }
                    assist = try await truthEngine.feedback(token:assist.token,equation:move.row.equation,colors:move.row.colors)
                }
                // 第二次打开同样设置的演示：空盘面的建议已缓存，第一步就带着建议
                let again = try await engine.demo(puzzle:puzzle,strategy:strategy)
                let firstMove = try await engine.step(token:again.token).moves[0]
                XCTAssertTrue(firstMove.suggestionsReady,"\(strategy) \(commutative)")
            }
        }
    }

    /// “全部关闭”只关 nerdlegame.com 及其子域，不误伤网址里碰巧带这几个字的页面。
    @MainActor func testOnlyNerdlePagesAreClosed() {
        for url in ["https://nerdlegame.com/","https://pro.nerdlegame.com/abc/6/x","https://mini.nerdlegame.com/game","HTTPS://MICRO.NERDLEGAME.COM/"] { XCTAssertTrue(ChromeBridge.isNerdlePage(url),url) }
        for url in ["https://www.google.com/search?q=nerdlegame.com","https://evilnerdlegame.com/","https://example.com/nerdlegame.com/","chrome://newtab/",""] { XCTAssertFalse(ChromeBridge.isNerdlePage(url),url) }
    }
}
