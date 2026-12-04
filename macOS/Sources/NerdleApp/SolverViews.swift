import SwiftUI
import Charts
import NerdleKit

struct SolverView: View {
    @EnvironmentObject var model: AppModel
    @Environment(\.compactLayout) private var compact
    var body: some View {
        VStack(alignment:.leading,spacing:0) {
            PageTitle(title:"机器解题",subtitle:"看一次猜测如何把可能性，变成确定的答案。") { ModeControls() }
            HStack { Button("随机演示") { model.startDemo() }.buttonStyle(PrimaryStyle(secondary:true)).help("R");if let game = model.game { Button("分析当前题目") { model.startDemo(puzzle:game.puzzle) }.buttonStyle(PrimaryStyle(secondary:true)) };Spacer();if let demo = model.demo { Chip(text:"\(demo.strategy.code) · \(demo.strategy.title)") } }.padding(.bottom,20).disabled(model.busy || model.autoplay)
            if let demo = model.demo {
                let layout = compact ? AnyLayout(VStackLayout(alignment:.leading,spacing:20)) : AnyLayout(HStackLayout(alignment:.top,spacing:20))
                layout {
                    Paper {
                        VStack(alignment:.leading,spacing:22) {
                            HStack { Text("\(demo.puzzle.length) 格 · 解题过程").font(.system(size:16,weight:.semibold));Spacer();Button(model.reveal ? "隐藏目标":"显示目标") { model.reveal.toggle() }.font(.system(size:11)).buttonStyle(.plain).foregroundStyle(Palette.secondary) }
                            if model.reveal { Text(demo.puzzle.answer.equationDisplay).font(.system(size:15,weight:.medium,design:.monospaced)).foregroundStyle(Palette.secondary) }
                            EquationBoard(length:demo.puzzle.length,rows:demo.moves.map(\.row),cursor:-1,size:42)
                            HStack { Button { model.stepDemo() } label: { Label("下一步",systemImage:"forward.frame") }.buttonStyle(PrimaryStyle()).disabled(model.busy || model.autoplay || demo.done).help("Return")
                                Button { model.togglePlayback() } label: { Label(model.autoplay ? "暂停":"自动演示",systemImage:model.autoplay ? "pause":"play") }.buttonStyle(PrimaryStyle(secondary:true)).disabled((model.busy && !model.autoplay) || demo.done).help("空格")
                            }
                            SolverKeyHints()
                            if demo.done { Text(demo.won ? "\(demo.moves.count) 步解出 · \(demo.puzzle.answer.equationDisplay)":"六次机会已用完 · \(demo.puzzle.answer.equationDisplay)").font(.system(size:13,weight:.medium)).foregroundStyle(demo.won ? Palette.sage:Palette.amber) }
                            if !demo.moves.isEmpty {
                                HStack(spacing:7) { Text("查看步骤").font(.system(size:11)).foregroundStyle(Palette.secondary);ForEach(demo.moves.indices,id:\.self) { i in Button("\(i+1)") { model.demoSelected = i }.buttonStyle(.plain).font(.system(size:12,weight:.semibold)).frame(width:30,height:30).background(i == model.demoSelected ? Palette.sageLight:Palette.empty,in:RoundedRectangle(cornerRadius:8)) };Spacer();Button { model.export(demo,name:"Nerdle-replay.json") } label: { Image(systemName:"square.and.arrow.up") }.buttonStyle(.plain).help("导出这次演示的 JSON") }
                            }
                        }
                    }
                    Paper {
                        if let move = demo.moves[safe:model.demoSelected] { MoveAnalysis(move:move) }
                        else { VStack(alignment:.leading,spacing:22) { Image(systemName:"sparkles").font(.system(size:28)).foregroundStyle(Palette.sage);Text("从第一步开始").font(.system(size:20,weight:.semibold));Text(demo.strategy.detail).font(.system(size:13)).foregroundStyle(Palette.secondary);Divider();Text("每一步会显示候选数量、期望与实际信息量、反馈分布和当时的建议。点击“下一步”查看。").font(.system(size:13)).foregroundStyle(Palette.secondary).lineSpacing(6) }.frame(maxWidth:.infinity,minHeight:400,alignment:.topLeading) }
                    }.frame(minWidth:360,maxWidth:.infinity)
                }
            } else { Paper { EmptyState(icon:"sparkles",title:"让机器走给你看",detail:"选择策略，开始一段逐步演示。支持查看历史步骤和导出结果。按 R 或 Return 开始。") } }
        }.background { KeyCapture(letters:["r"]) { model.solverKey($0) }.frame(width:0,height:0) }
    }
}
struct SolverKeyHints: View {
    var body: some View {
        Text("R 新题 · Return 下一步 · 空格 自动演示 · ← → 查看各步").font(.system(size:10)).foregroundStyle(Palette.secondary)
    }
}
struct MoveAnalysis: View {
    let move: DemoMove
    var body: some View {
        VStack(alignment:.leading,spacing:22) {
            VStack(alignment:.leading,spacing:8) { Text("第 \(move.id) 步 · \(move.row.equation.equationDisplay)").font(.system(size:17,weight:.semibold,design:.monospaced));Text("候选 \(move.before.formatted()) → \(move.after.formatted())").font(.system(size:12)).monospacedDigit().foregroundStyle(Palette.secondary) }
            HStack { Metric(title:"期望信息量",value:String(format:"%.2f bit",move.information),color:Palette.sage);Metric(title:"实际信息量",value:String(format:"%.2f bit",move.actualInformation)) }
            VStack(alignment:.leading,spacing:10) {
                Text("可能出现的反馈组").font(.system(size:12,weight:.medium))
                Chart(Array(move.buckets.enumerated()),id:\.element.id) { item in
                    BarMark(x:.value("组",item.offset),y:.value("高度",log2(Double(item.element.size))+1))
                        .foregroundStyle(item.element.actual ? Palette.amber:Palette.sage.opacity(0.55))
                }.chartXAxis(.hidden).chartYAxis(.hidden).frame(height:90)
                Text("按大小抽样最多 60 组 · 对数高度 · 杏色为实际反馈").font(.system(size:10)).foregroundStyle(Palette.secondary)
            }
            Divider()
            if move.suggestionsReady { AdviceTable(suggestions:move.suggestions,recommended:move.row.equation) }
            else { HStack(spacing:10) { ProgressView().controlSize(.small);Text("正在计算这一步的其它建议…").font(.system(size:12)).foregroundStyle(Palette.secondary) }.frame(maxWidth:.infinity,minHeight:120,alignment:.center) }
            HStack { Text("直接猜中 \(move.pWin.formatted(.percent.precision(.fractionLength(1))))");Spacer();Text("\(Int(move.milliseconds)) ms") }.font(.system(size:10)).monospacedDigit().foregroundStyle(Palette.secondary)
        }
    }
}
struct AssistantView: View {
    @EnvironmentObject var model: AppModel
    @Environment(\.compactLayout) private var compact
    var body: some View {
        VStack(alignment:.leading,spacing:0) {
            PageTitle(title:"解题辅助",subtitle:"输入你的猜测与颜色，保留每一条有用的线索。") { ModeControls() }
            HStack { Button(model.assistant == nil ? "开始辅助":"新建记录") { model.startAssistant() }.buttonStyle(PrimaryStyle(secondary:true));Spacer();if let a = model.assistant { Chip(text:"\(a.length) 格 · \(a.commutative ? "交换律开启":"精确判胜")") } }.padding(.bottom,20).disabled(model.busy)
            if let assistant = model.assistant {
                let layout = compact ? AnyLayout(VStackLayout(alignment:.leading,spacing:20)) : AnyLayout(HStackLayout(alignment:.top,spacing:20))
                layout {
                    Paper {
                        VStack(alignment:.leading,spacing:20) {
                            HStack { Text(assistant.solved ? "已解出这道题":"\(model.assistEditing ? "第二步 · 标记颜色":"第一步 · 输入猜测")").font(.system(size:16,weight:.semibold));Spacer();Button { model.undoFeedback() } label: { Label("撤销",systemImage:"arrow.uturn.backward") }.font(.system(size:11)).buttonStyle(.plain).disabled(model.busy || assistant.rows.isEmpty) }
                            EquationBoard(length:assistant.length,rows:assistant.rows,draft:assistant.solved ? "":model.assistInput,draftColors:model.assistEditing ? model.assistColors:nil,cursor:assistant.solved ? -1:model.assistEditing ? model.assistCursor:model.assistInput.count,size:42) { i in
                                if model.assistEditing && !model.busy { model.assistCursor = i;model.assistColors[i] = (model.assistColors[i]+1)%3 }
                            }
                            if assistant.solved { Text("可以撤销修改反馈，或开始下一段记录。").font(.system(size:13)).foregroundStyle(Palette.sage) }
                            else if model.assistEditing {
                                Text("点击格子循环切换颜色，也可以选择下方颜色。填完后确认。").font(.system(size:12)).foregroundStyle(Palette.secondary)
                                HStack(spacing:10) { colorButton(2,"绿 · 位置对");colorButton(1,"紫 · 位置错");colorButton(0,"灰 · 不存在") }
                                HStack { Button("确认反馈") { model.submitFeedback() }.buttonStyle(PrimaryStyle());Button("修改等式") { model.assistEditing = false }.buttonStyle(PrimaryStyle(secondary:true)) }.disabled(model.busy)
                            } else {
                                HStack { TextField("输入 \(assistant.length) 格等式",text:$model.assistInput).textFieldStyle(.plain).font(.system(size:19,weight:.medium,design:.monospaced)).onSubmit { model.editAssist() };Button { model.assistInput = assistant.recommended ?? "" } label: { Image(systemName:"wand.and.stars") }.buttonStyle(.plain).help("填入当前推荐") }.padding(15).background(Palette.empty,in:RoundedRectangle(cornerRadius:10))
                                Button("下一步：标记颜色") { model.editAssist() }.buttonStyle(PrimaryStyle()).disabled(model.busy)
                            }
                        }
                    }
                    VStack(spacing:20) {
                        Paper { VStack(alignment:.leading,spacing:20) { HStack { Metric(title:"剩余候选",value:assistant.candidates.formatted(),color:Palette.sage);Metric(title:"不确定性",value:String(format:"%.2f bit",log2(Double(max(1,assistant.candidates))))) };Divider();if let recommended = assistant.recommended { Text("当前推荐").font(.system(size:11)).foregroundStyle(Palette.secondary);Text(recommended.equationDisplay).font(.system(size:21,weight:.semibold,design:.monospaced)).foregroundStyle(Palette.sage) };AdviceTable(suggestions:assistant.suggestions,recommended:assistant.recommended) { model.assistInput = $0;model.assistEditing = false } } }
                        if !assistant.sample.isEmpty { Paper { VStack(alignment:.leading,spacing:12) { Text("候选示例").font(.system(size:12,weight:.semibold));Text(assistant.sample.prefix(6).map(\.equationDisplay).joined(separator:"\n")).font(.system(size:12,design:.monospaced)).foregroundStyle(Palette.secondary).lineSpacing(6) }.frame(maxWidth:.infinity,alignment:.leading) } }
                    }.frame(minWidth:360,maxWidth:.infinity)
                }
            } else { Paper { EmptyState(icon:"hand.point.up.left",title:"把线索留在这里",detail:"支持 5–10 格。等式会先校验；矛盾反馈保留在草稿中，便于修改。") } }
        }
    }
    func colorButton(_ color: Int,_ title: String) -> some View { Button { model.color(color) } label: { Text(title).font(.system(size:11,weight:.medium)).foregroundStyle(color == 0 ? Palette.ink:.white).padding(.horizontal,12).frame(height:35).background(color == 2 ? Palette.sage : color == 1 ? Palette.purple:Palette.absent,in:RoundedRectangle(cornerRadius:8)) }.buttonStyle(.plain).disabled(model.busy) }
}
