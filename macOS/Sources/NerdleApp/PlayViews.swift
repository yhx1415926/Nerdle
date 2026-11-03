import SwiftUI
import NerdleKit

struct HomeView: View {
    @EnvironmentObject var model: AppModel
    let columns = [GridItem(.flexible(),spacing:18),GridItem(.flexible(),spacing:18)]
    var body: some View {
        VStack(alignment:.leading,spacing:28) {
            HStack { VStack(alignment:.leading,spacing:14) { Chip(text:"NERDLE · 在数字里找答案");Text("一个等式，\n六次机会。").font(.system(size:42,weight:.semibold)).lineSpacing(5);Text("用每一次颜色反馈，靠近藏起来的等式。").font(.system(size:15)).foregroundStyle(Palette.secondary) };Spacer();EquationMark().padding(.trailing,22) }.padding(.vertical,18)
            LazyVGrid(columns:columns,spacing:18) {
                homeCard("每日一题","同一天，同一道 10 格挑战。","sun.max",prominent:true) { model.start(daily:true,length:10,difficulty:.any) }
                homeCard("随机一题","从本地题库里，遇见一道新题。","shuffle") { model.start(length:10,difficulty:.any) }
                homeCard("按难度挑战","选择简单、普通或困难。","dial.medium") { model.showDifficulty = true }
                homeCard("自定义出题","写下一个等式，分享给朋友。","square.and.pencil") { model.openEditor(.custom) }
                homeCard("经典 8 格","更短的等式，同样的六次机会。","square.grid.3x2") { model.start(length:8,difficulty:.any) }
                homeCard("输入分享码","继续朋友发来的一道挑战。","link") { model.openEditor(.share) }
            }
            if let game = model.game {
                Button { model.destination = .game } label: { HStack { Image(systemName:"arrow.uturn.right");Text("\(game.status == .playing ? "继续上局":"查看上局") · \(game.puzzle.length) 格 \(game.puzzle.title)");Spacer();Text("\(game.rows.count)/6").monospacedDigit();Image(systemName:"arrow.right") }.font(.system(size:13)).foregroundStyle(Palette.sage).padding(18).background(Palette.sageLight,in:RoundedRectangle(cornerRadius:12)) }.buttonStyle(.plain)
            }
        }
    }
    func homeCard(_ title: String,_ detail: String,_ icon: String,prominent: Bool = false,action: @escaping ()->Void) -> some View {
        Button(action:action) { HStack(alignment:.center,spacing:17) { Image(systemName:icon).font(.system(size:22,weight:.regular)).foregroundStyle(Palette.sage).frame(width:48,height:48).background(Palette.sageLight,in:RoundedRectangle(cornerRadius:12));VStack(alignment:.leading,spacing:9) { Text(title).font(.system(size:17,weight:.semibold));Text(detail).font(.system(size:12)).foregroundStyle(Palette.secondary) };Spacer();Image(systemName:"arrow.up.right").foregroundStyle(Palette.secondary.opacity(0.6)) }.padding(23).frame(maxWidth:.infinity,minHeight:105).background(prominent ? Palette.sageLight.opacity(0.35):.white,in:RoundedRectangle(cornerRadius:17)).overlay(RoundedRectangle(cornerRadius:17).stroke(prominent ? Palette.sage.opacity(0.35):Palette.border,lineWidth:1)) }.buttonStyle(.plain).disabled(model.busy)
    }
}
struct EquationMark: View {
    let symbols = ["1","2","+","3","=","15"]
    var body: some View { VStack(spacing:10) { HStack(spacing:10) { Tile(character:"1",color:2,size:58);Tile(character:"2",color:1,size:58);Tile(character:"+",size:58) };HStack(spacing:10) { Tile(character:"3",size:58);Tile(character:"=",color:2,size:58);Tile(character:"15",color:1,size:58) } }.rotationEffect(.degrees(-5)) }
}
struct GameView: View {
    @EnvironmentObject var model: AppModel
    var body: some View {
        VStack(alignment:.leading,spacing:0) {
            PageTitle(title:"猜等式",subtitle:"每一个颜色，都在缩小答案的范围。") {
                HStack { Picker("难度",selection:$model.difficulty) { ForEach(PuzzleDifficulty.allCases) { d in Text(d.title).tag(d) } }.frame(width:110);Picker("长度",selection:$model.length) { Text("10 格").tag(10);Text("8 格").tag(8) }.frame(width:90);Button("新题") { model.start() }.buttonStyle(PrimaryStyle(secondary:true)) }.labelsHidden().disabled(model.busy)
            }
            if let game = model.game {
                HStack(alignment:.top,spacing:20) {
                    Paper {
                        VStack(spacing:20) {
                            HStack { VStack(alignment:.leading,spacing:6) { Text(game.puzzle.title).font(.system(size:16,weight:.semibold));Text("\(game.puzzle.length) 个字符 · \(game.puzzle.commutative ? "接受交换律等价答案":"精确位置判胜")").font(.system(size:11)).foregroundStyle(Palette.secondary) };Spacer();Chip(text:game.status == .won ? "已解出":game.status == .lost ? "本局结束":"第 \(game.rows.count+1)/6 次") }
                            EquationBoard(length:game.puzzle.length,rows:game.rows,draft:game.status == .playing ? model.input:"",cursor:game.status == .playing ? model.input.count:-1)
                            if game.status == .playing {
                                HStack { Text("已输入 \(model.input.count)/\(game.puzzle.length)").font(.system(size:11)).foregroundStyle(Palette.secondary);Spacer();Text("键盘 * / 对应 × ÷").font(.system(size:11)).foregroundStyle(Palette.secondary) }
                                GameKeyboard(colors:game.keyColors,disabled:model.busy,action:model.key)
                            } else {
                                VStack(spacing:10) { Text(game.status == .won ? (game.equivalentWin ? "交换顺序，也是一种答案。":"解出来了！") : "下一道题，再试一次。").font(.system(size:19,weight:.semibold)).foregroundStyle(Palette.sage);Text(game.puzzle.answer.equationDisplay).font(.system(size:22,weight:.medium,design:.monospaced));HStack { Button("再来一题") { model.start(length:game.puzzle.length,difficulty:game.puzzle.difficulty) }.buttonStyle(PrimaryStyle());Button("看机器怎么解") { model.startDemo(puzzle:game.puzzle) }.buttonStyle(PrimaryStyle(secondary:true)) } }.padding(.vertical,10)
                            }
                        }.frame(minWidth:CGFloat(game.puzzle.length)*55+7,maxWidth:.infinity)
                    }
                    VStack(alignment:.leading,spacing:18) {
                        Paper { VStack(alignment:.leading,spacing:20) { Text("读懂颜色").font(.system(size:16,weight:.semibold));legend(2,"位置正确","字符和位置都对。");legend(1,"换个位置","答案里有这个字符。");legend(0,"排除字符","不存在，或次数已经用完。");Divider();Text("先乘除，后加减。\n每次提交都必须是成立的等式。").font(.system(size:12)).foregroundStyle(Palette.secondary).lineSpacing(6) } }
                        Paper { VStack(alignment:.leading,spacing:14) { HStack { Image(systemName:"lightbulb");Text("需要一点思路？").font(.system(size:14,weight:.semibold)) }.foregroundStyle(Palette.sage)
                            if let hint = model.hint { Text(hint.equationDisplay).font(.system(size:17,weight:.semibold,design:.monospaced));Button("填入这条建议") { model.useHint() }.buttonStyle(PrimaryStyle(secondary:true)) }
                            else { Text("用 \(model.available(model.strategy,length:game.puzzle.length) ? model.strategy.code : "E4") 分析当前局面。使用提示会记入本局记录。").font(.system(size:12)).foregroundStyle(Palette.secondary);Button("获取提示") { model.requestHint() }.buttonStyle(PrimaryStyle(secondary:true)).disabled(game.status != .playing || model.busy) }
                        }.frame(maxWidth:.infinity,alignment:.leading) }
                        Button { model.copy(game.puzzle.shareCode) } label: { Label("复制题码",systemImage:"square.on.square") }.buttonStyle(.plain).font(.system(size:12)).foregroundStyle(Palette.secondary)
                        if game.status != .playing { Button { model.copy(model.scoreText()) } label: { Label("复制成绩",systemImage:"square.and.arrow.up") }.buttonStyle(.plain).font(.system(size:12)).foregroundStyle(Palette.secondary) }
                    }.frame(width:255)
                }
            } else { Paper { EmptyState(icon:"square.grid.3x3",title:"选一道题，开始推理",detail:"从每日题、随机题或自定义等式开始。") };Button("随机开始") { model.start() }.buttonStyle(PrimaryStyle()).padding(.top,20) }
        }.background { if model.editor == nil { KeyCapture(handler:model.key).frame(width:0,height:0) } }
    }
    func legend(_ color: Int,_ title: String,_ detail: String) -> some View { HStack(spacing:11) { Tile(character:color == 2 ? "=" : color == 1 ? "+":"7",color:color,size:34);VStack(alignment:.leading,spacing:5) { Text(title).font(.system(size:12,weight:.semibold));Text(detail).font(.system(size:10)).foregroundStyle(Palette.secondary) } } }
}
struct PuzzleEditor: View {
    @EnvironmentObject var model: AppModel
    let mode: EditorMode
    @Environment(\.dismiss) private var dismiss
    @FocusState private var focused: Bool
    var body: some View {
        VStack(alignment:.leading,spacing:22) {
            HStack { Text(mode == .custom ? "自定义出题":"打开分享题").font(.system(size:25,weight:.semibold));Spacer();Button { dismiss() } label: { Image(systemName:"xmark") }.buttonStyle(.plain) }
            if let puzzle = model.createdPuzzle {
                Chip(text:"等式校验通过")
                Text(puzzle.answer.equationDisplay).font(.system(size:29,weight:.medium,design:.monospaced)).frame(maxWidth:.infinity).padding(.vertical,12)
                HStack { Text(puzzle.shareCode).font(.system(size:18,weight:.semibold,design:.monospaced));Spacer();Button("复制题码") { model.copy(puzzle.shareCode) }.buttonStyle(PrimaryStyle(secondary:true)) }.padding(18).background(Palette.sageLight,in:RoundedRectangle(cornerRadius:12))
                Text("将题码交给朋友，对方输入题码即可打开同一道题。").font(.system(size:12)).foregroundStyle(Palette.secondary)
                HStack { Button("开始这道题") { dismiss();model.play(puzzle) }.buttonStyle(PrimaryStyle());Button("重新编辑") { model.createdPuzzle = nil;model.officialLink = nil;focused = true }.buttonStyle(PrimaryStyle(secondary:true)) }
                Divider()
                Text("也可以生成官方 Pro 自定义题链接。仅点击后会向 Nerdle 官方发送这个等式。").font(.system(size:11)).foregroundStyle(Palette.secondary)
                if let link = model.officialLink { HStack { Link("在浏览器打开",destination:link);Button("复制链接") { model.copy(link.absoluteString) } }.font(.system(size:12)) }
                else { Button("生成官方链接") { model.generateOfficialLink() }.disabled(model.busy) }
            } else {
                Text(mode == .custom ? "输入 5–10 个字符、含四则运算的成立等式。":"输入以 NB- 开头的分享码。").font(.system(size:13)).foregroundStyle(Palette.secondary)
                TextField(mode == .custom ? "例如 12+35-7=40":"NB-XXXXXXXXXX",text:$model.editorText).textFieldStyle(.plain).font(.system(size:23,weight:.medium,design:.monospaced)).padding(20).background(.white,in:RoundedRectangle(cornerRadius:12)).overlay(RoundedRectangle(cornerRadius:12).stroke(Palette.border)).focused($focused).onSubmit { model.createPuzzle() }
                if !model.editorError.isEmpty { Text(model.editorError).font(.system(size:12)).foregroundStyle(Palette.amber) }
                HStack { Spacer();Button(mode == .custom ? "校验并生成题码":"打开题目") { model.createPuzzle() }.buttonStyle(PrimaryStyle()).disabled(model.busy || model.editorText.isEmpty) }
            }
            if !model.note.isEmpty { Text(model.note).font(.system(size:12)).foregroundStyle(model.noteIsError ? Palette.amber:Palette.sage) }
        }.padding(32).frame(width:570).background(Palette.background).foregroundStyle(Palette.ink).onAppear { focused = true }
    }
}

struct DifficultyPicker: View {
    @EnvironmentObject var model: AppModel
    @Environment(\.dismiss) private var dismiss
    var body: some View {
        VStack(alignment:.leading,spacing:22) {
            HStack { Text("选择挑战难度").font(.system(size:25,weight:.semibold));Spacer();Button { dismiss() } label: { Image(systemName:"xmark") }.buttonStyle(.plain) }
            Text("根据运算结构和重复字符分档，选择适合现在的节奏。").font(.system(size:13)).foregroundStyle(Palette.secondary)
            Picker("等式长度",selection:$model.length) { Text("10 格").tag(10);Text("8 格").tag(8) }.pickerStyle(.segmented).frame(width:190)
            ForEach([PuzzleDifficulty.easy,.normal,.hard]) { difficulty in
                Button { model.difficulty = difficulty;dismiss();model.start(difficulty:difficulty) } label: {
                    HStack { VStack(alignment:.leading,spacing:8) { Text(difficulty.title).font(.system(size:18,weight:.semibold));Text(difficulty == .easy ? "从较直观的运算组合开始。":difficulty == .normal ? "多一些组合，多一点推理。":"尝试更复杂的运算与字符结构。").font(.system(size:12)).foregroundStyle(Palette.secondary) };Spacer();Image(systemName:"arrow.right").foregroundStyle(Palette.sage) }.padding(21).frame(maxWidth:.infinity).background(.white,in:RoundedRectangle(cornerRadius:13)).overlay(RoundedRectangle(cornerRadius:13).stroke(Palette.border))
                }.buttonStyle(.plain).disabled(model.busy)
            }
        }.padding(30).frame(width:480).foregroundStyle(Palette.ink).background(Palette.background)
    }
}
