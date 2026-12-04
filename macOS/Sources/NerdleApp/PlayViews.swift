import SwiftUI
import NerdleKit

struct HomeView: View {
    @EnvironmentObject var model: AppModel
    private let columns = [GridItem(.flexible(),spacing:16),GridItem(.flexible(),spacing:16)]
    var body: some View {
        VStack(alignment:.leading,spacing:24) {
            HStack {
                Label("每天一点，推理的乐趣",systemImage:"sparkle").font(.system(size:12,weight:.medium)).foregroundStyle(Palette.secondary)
                Spacer()
                Text(Date.now,format:.dateTime.year().month().day().locale(Locale(identifier:"zh_CN"))).font(.system(size:12,design:.monospaced)).foregroundStyle(Palette.secondary)
            }
            HStack(spacing:28) {
                VStack(alignment:.leading,spacing:19) {
                    Text("N E R D L E  /  数字谜题").font(.system(size:11,weight:.semibold)).foregroundStyle(.white.opacity(0.65))
                    Text("一个等式，\n六次机会。").font(.system(size:42,weight:.bold)).tracking(-1).lineSpacing(4)
                    Text("观察颜色、发现线索，\n让每一步都更接近答案。").font(.system(size:14)).lineSpacing(6).foregroundStyle(.white.opacity(0.75))
                    Button { model.start(daily:true,length:10,difficulty:.any) } label: {
                        HStack(spacing:12) { Image(systemName:"sun.max.fill");Text("开启每日挑战");Image(systemName:"arrow.right") }
                            .font(.system(size:14,weight:.semibold)).padding(.horizontal,20).padding(.vertical,14)
                            .foregroundStyle(Palette.forest).background(Color(hex:0xD7EDB9),in:RoundedRectangle(cornerRadius:12))
                    }.buttonStyle(.plain).disabled(model.busy)
                }
                Spacer(minLength:0)
                EquationMark().frame(width:330).padding(.trailing,8)
            }.foregroundStyle(.white).padding(32).frame(maxWidth:.infinity,alignment:.leading)
                .background(LinearGradient(colors:[Palette.forest,Color(hex:0x315D48)],startPoint:.topLeading,endPoint:.bottomTrailing),in:RoundedRectangle(cornerRadius:24))
            if let game = model.game {
                Button { model.destination = .game } label: {
                    HStack(spacing:14) {
                        Image(systemName:game.status == .playing ? "play.circle.fill":"checkmark.circle.fill").font(.system(size:26))
                        VStack(alignment:.leading,spacing:5) {
                            Text(game.status == .playing ? "接着上次的思路":"回看上一局").font(.system(size:14,weight:.semibold))
                            Text("\(game.puzzle.length) 格 · \(game.puzzle.title)").font(.system(size:11)).foregroundStyle(Palette.secondary)
                        }
                        Spacer()
                        HStack(spacing:4) { ForEach(0..<6,id:\.self) { i in Capsule().fill(i < game.rows.count ? Palette.sage:Palette.sage.opacity(0.15)).frame(width:19,height:5) } }
                        Text("\(game.rows.count)/6").font(.system(size:12,design:.monospaced)).padding(.horizontal,8)
                        Image(systemName:"arrow.right")
                    }.foregroundStyle(Palette.sage).padding(20).background(Palette.sageLight,in:RoundedRectangle(cornerRadius:16))
                }.buttonStyle(.plain)
            }
            HStack { Text("按自己的节奏玩").font(.system(size:18,weight:.semibold));Spacer();Button { model.openEditor(.share) } label: { Label("输入分享码",systemImage:"link") }.buttonStyle(.plain).font(.system(size:12,weight:.medium)).foregroundStyle(Palette.sage).disabled(model.busy) }
            LazyVGrid(columns:columns,spacing:16) {
                homeCard("随机一题","10 格 · 每次都有新发现","shuffle",color:Palette.sage) { model.start(length:10,difficulty:.any) }
                homeCard("经典 8 格","短一点的等式，一样的乐趣","square.grid.3x2",color:Palette.purple) { model.start(length:8,difficulty:.any) }
                homeCard("按难度挑战","简单、普通、困难，随你选择","dial.medium",color:Palette.amber) { model.showDifficulty = true }
                homeCard("自定义出题","把你想到的等式，变成挑战","square.and.pencil",color:Palette.sage) { model.openEditor(.custom) }
            }
            HStack(spacing:24) {
                Label("6 次机会",systemImage:"square.grid.2x3")
                Label("自动保存",systemImage:"checkmark.circle")
                Label("离线也能玩",systemImage:"wifi.slash")
                Spacer()
                Button("了解玩法 →") { model.destination = .help }.buttonStyle(.plain)
            }.font(.system(size:11)).foregroundStyle(Palette.secondary).padding(.horizontal,4)
        }
    }
    func homeCard(_ title: String,_ detail: String,_ icon: String,color: Color,action: @escaping ()->Void) -> some View {
        Button(action:action) {
            HStack(spacing:16) {
                Image(systemName:icon).font(.system(size:22)).foregroundStyle(color).frame(width:48,height:48).background(color.opacity(0.09),in:RoundedRectangle(cornerRadius:14))
                VStack(alignment:.leading,spacing:8) { Text(title).font(.system(size:16,weight:.semibold));Text(detail).font(.system(size:12)).foregroundStyle(Palette.secondary) }
                Spacer(minLength:0)
                Image(systemName:"arrow.up.right").font(.system(size:13)).foregroundStyle(Palette.secondary.opacity(0.6))
            }.padding(22).frame(maxWidth:.infinity,minHeight:96).background(.white,in:RoundedRectangle(cornerRadius:17)).overlay(RoundedRectangle(cornerRadius:17).stroke(Palette.border,lineWidth:1))
        }.buttonStyle(CardButtonStyle()).disabled(model.busy)
    }
}
struct CardButtonStyle: ButtonStyle {
    @Environment(\.isEnabled) private var enabled
    func makeBody(configuration: Configuration) -> some View {
        configuration.label.opacity(!enabled ? 0.5:configuration.isPressed ? 0.7:1)
    }
}
struct EquationMark: View {
    private let examples = ["48-32=16","9+8-3=14","6*4-9=15"]
    private let feedback = [[1,0,1,0,0,2,2,1],[1,0,0,2,0,2,2,1],[2,2,2,2,2,2,2,2]]
    var body: some View {
        VStack(alignment:.leading,spacing:10) {
            HStack { Text("每一格，都是线索");Spacer();Image(systemName:"sparkles") }.font(.system(size:11,weight:.medium)).foregroundStyle(.white.opacity(0.65)).padding(.bottom,6)
            ForEach(examples.indices,id:\.self) { row in
                HStack(spacing:5) {
                    ForEach(Array(examples[row].enumerated()),id:\.offset) { i,c in
                        Text(String(c).equationDisplay).font(.system(size:20,weight:.semibold,design:.rounded))
                            .frame(width:31,height:38).background(feedback[row][i] == 2 ? Palette.sage : feedback[row][i] == 1 ? Palette.purple : .white.opacity(0.12),in:RoundedRectangle(cornerRadius:7))
                    }
                }
            }
            HStack(spacing:5) { Circle().fill(Color(hex:0xD7EDB9)).frame(width:5,height:5);Text("观察 · 排除 · 解答").font(.system(size:10)).foregroundStyle(.white.opacity(0.65)) }.padding(.top,10)
        }.padding(23).background(.white.opacity(0.045),in:RoundedRectangle(cornerRadius:18))
            .overlay(RoundedRectangle(cornerRadius:18).stroke(.white.opacity(0.1))).rotationEffect(.degrees(-3)).accessibilityHidden(true)
    }
}
struct GameView: View {
    @EnvironmentObject var model: AppModel
    @Environment(\.compactLayout) private var compact
    var body: some View {
        VStack(alignment:.leading,spacing:0) {
            PageTitle(title:"猜等式",subtitle:"每一个颜色，都在缩小答案的范围。") {
                HStack { Picker("难度",selection:$model.difficulty) { ForEach(PuzzleDifficulty.allCases) { d in Text(d.title).tag(d) } }.frame(width:110);Picker("长度",selection:$model.length) { ForEach(5...10,id:\.self) { Text("\($0) 格").tag($0) } }.frame(width:90);Button("新题") { model.start() }.buttonStyle(PrimaryStyle(secondary:true)) }.labelsHidden().disabled(model.busy)
            }
            if let game = model.game {
                let layout = compact ? AnyLayout(VStackLayout(alignment:.leading,spacing:20)) : AnyLayout(HStackLayout(alignment:.top,spacing:20))
                layout {
                    Paper {
                        VStack(spacing:20) {
                            HStack { VStack(alignment:.leading,spacing:6) { Text(game.puzzle.title).font(.system(size:16,weight:.semibold));Text("\(game.puzzle.length) 个字符 · \(game.puzzle.commutative ? "接受交换律等价答案":"精确位置判胜")").font(.system(size:11)).foregroundStyle(Palette.secondary) };Spacer();Chip(text:game.status == .won ? "已解出":game.status == .lost ? "本局结束":"第 \(game.rows.count+1)/6 次") }
                            EquationBoard(length:game.puzzle.length,rows:game.rows,draft:game.status == .playing ? model.input:"",cursor:game.status == .playing ? model.inputCursor:-1) { index in
                                if game.status == .playing { model.setInputCursor(index) }
                            }.padding(.vertical,8)
                            if game.status == .playing {
                                HStack(spacing:14) {
                                    Text("已输入 \(model.input.count)/\(game.puzzle.length)").monospacedDigit()
                                    Spacer()
                                    Button { model.pasteInput() } label: { Label("粘贴",systemImage:"doc.on.clipboard") }.help("粘贴整条等式（⌘V）")
                                    Button { model.key("clear") } label: { Label("清空",systemImage:"xmark.circle") }.disabled(model.input.isEmpty)
                                }.buttonStyle(.plain).font(.system(size:11)).foregroundStyle(Palette.secondary).disabled(model.busy)
                                GameKeyboard(colors:game.keyColors,disabled:model.busy,action:model.key)
                                Text("← → 移动光标 · 点击格子定位 · Enter 提交").font(.system(size:10)).foregroundStyle(Palette.secondary)
                            } else {
                                VStack(spacing:10) { Text(game.status == .won ? (game.equivalentWin ? "交换顺序，也是一种答案。":"解出来了！") : "下一道题，再试一次。").font(.system(size:19,weight:.semibold)).foregroundStyle(Palette.sage);Text(game.puzzle.answer.equationDisplay).font(.system(size:22,weight:.medium,design:.monospaced));HStack { Button("再来一题") { model.start(length:game.puzzle.length,difficulty:game.puzzle.difficulty) }.buttonStyle(PrimaryStyle());Button("看机器怎么解") { model.startDemo(puzzle:game.puzzle) }.buttonStyle(PrimaryStyle(secondary:true)) } }.padding(.vertical,10)
                            }
                        }.frame(minWidth:550,maxWidth:.infinity)
                    }
                    VStack(alignment:.leading,spacing:18) {
                        Paper { VStack(alignment:.leading,spacing:20) { Text("读懂颜色").font(.system(size:16,weight:.semibold));legend(2,"位置正确","字符和位置都对。");legend(1,"换个位置","答案里有这个字符。");legend(0,"排除字符","不存在，或次数已经用完。");Divider();Text("先乘除，后加减。\n每次提交都必须是成立的等式。").font(.system(size:12)).foregroundStyle(Palette.secondary).lineSpacing(6) } }
                        Paper { VStack(alignment:.leading,spacing:14) { HStack { Image(systemName:"lightbulb");Text("需要一点思路？").font(.system(size:14,weight:.semibold)) }.foregroundStyle(Palette.sage)
                            if let hint = model.hint { Text(hint.equationDisplay).font(.system(size:17,weight:.semibold,design:.monospaced));Button("填入这条建议") { model.useHint() }.buttonStyle(PrimaryStyle(secondary:true)) }
                            else { Text("用 \(model.available(model.strategy,length:game.puzzle.length) ? model.strategy.code : "E4") 分析当前局面。使用提示会记入本局记录。").font(.system(size:12)).foregroundStyle(Palette.secondary);Button("获取提示") { model.requestHint() }.buttonStyle(PrimaryStyle(secondary:true)).disabled(game.status != .playing || model.busy) }
                        }.frame(maxWidth:.infinity,alignment:.leading) }
                        Button { model.copy(game.puzzle.shareCode) } label: { Label("复制题码",systemImage:"square.on.square") }.buttonStyle(.plain).font(.system(size:12)).foregroundStyle(Palette.secondary)
                        if game.status != .playing { Button { model.copy(model.scoreText()) } label: { Label("复制成绩",systemImage:"square.and.arrow.up") }.buttonStyle(.plain).font(.system(size:12)).foregroundStyle(Palette.secondary) }
                    }.frame(width:compact ? nil:255).frame(maxWidth:compact ? .infinity:nil,alignment:.leading)
                }
            } else { Paper { EmptyState(icon:"square.grid.3x3",title:"选一道题，开始推理",detail:"从每日题、随机题或自定义等式开始。") };Button("随机开始") { model.start() }.buttonStyle(PrimaryStyle()).padding(.top,20) }
        }.background { if model.editor == nil { KeyCapture(letters:model.game?.status == .playing ? [] : ["r"],handler:{ text in if text == "paste" { model.pasteInput() } else { model.key(text) } }).frame(width:0,height:0) } }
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
            HStack { Text(mode == .custom ? "自定义出题":"打开分享题").font(.system(size:25,weight:.semibold));Spacer();Button { dismiss() } label: { Image(systemName:"xmark") }.buttonStyle(.plain).disabled(model.busy) }
            if let puzzle = model.createdPuzzle {
                Chip(text:"等式校验通过")
                Text(puzzle.answer.equationDisplay).font(.system(size:29,weight:.medium,design:.monospaced)).frame(maxWidth:.infinity).padding(.vertical,12)
                HStack { Text(puzzle.shareCode).font(.system(size:18,weight:.semibold,design:.monospaced));Spacer();Button("复制题码") { model.copy(puzzle.shareCode) }.buttonStyle(PrimaryStyle(secondary:true)) }.padding(18).background(Palette.sageLight,in:RoundedRectangle(cornerRadius:12))
                Text("将题码交给朋友，对方输入题码即可打开同一道题。").font(.system(size:12)).foregroundStyle(Palette.secondary)
                HStack { Button("开始这道题") { dismiss();model.play(puzzle) }.buttonStyle(PrimaryStyle());Button("重新编辑") { model.createdPuzzle = nil;model.officialLink = nil;focused = true }.buttonStyle(PrimaryStyle(secondary:true)) }.disabled(model.busy)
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
        }.padding(32).frame(width:570).background(Palette.background).foregroundStyle(Palette.ink).onAppear { focused = true }.interactiveDismissDisabled(model.busy)
    }
}

struct DifficultyPicker: View {
    @EnvironmentObject var model: AppModel
    @Environment(\.dismiss) private var dismiss
    var body: some View {
        VStack(alignment:.leading,spacing:22) {
            HStack { Text("选择挑战难度").font(.system(size:25,weight:.semibold));Spacer();Button { dismiss() } label: { Image(systemName:"xmark") }.buttonStyle(.plain) }
            Text("根据运算结构和重复字符分档，选择适合现在的节奏。").font(.system(size:13)).foregroundStyle(Palette.secondary)
            Picker("等式长度",selection:$model.length) { ForEach(5...10,id:\.self) { Text("\($0) 格").tag($0) } }.pickerStyle(.segmented).frame(width:340)
            ForEach([PuzzleDifficulty.easy,.normal,.hard]) { difficulty in
                Button { model.difficulty = difficulty;dismiss();model.start(difficulty:difficulty) } label: {
                    HStack { VStack(alignment:.leading,spacing:8) { Text(difficulty.title).font(.system(size:18,weight:.semibold));Text(difficulty == .easy ? "从较直观的运算组合开始。":difficulty == .normal ? "多一些组合，多一点推理。":"尝试更复杂的运算与字符结构。").font(.system(size:12)).foregroundStyle(Palette.secondary) };Spacer();Image(systemName:"arrow.right").foregroundStyle(Palette.sage) }.padding(21).frame(maxWidth:.infinity).background(.white,in:RoundedRectangle(cornerRadius:13)).overlay(RoundedRectangle(cornerRadius:13).stroke(Palette.border))
                }.buttonStyle(.plain).disabled(model.busy)
            }
        }.padding(30).frame(width:480).foregroundStyle(Palette.ink).background(Palette.background)
    }
}
