import SwiftUI
import Charts
import NerdleKit

struct BenchmarkView: View {
    @EnvironmentObject var model: AppModel
    var body: some View {
        VStack(alignment:.leading,spacing:0) {
            PageTitle(title:"策略比较",subtitle:"在同一批小样本题目上，比较不同解题思路。") {
                HStack { Picker("长度",selection:$model.length) { ForEach(5...10,id:\.self) { Text("\($0) 格").tag($0) } }.frame(width:95);Picker("数量",selection:$model.benchmarkSample) { ForEach([10,25,50,100],id:\.self) { n in Text("\(n) 题").tag(n) } }.frame(width:105) }.labelsHidden().disabled(model.benchmarkRunning)
            }
            Paper {
                VStack(alignment:.leading,spacing:20) {
                    Text("选择策略").font(.system(size:15,weight:.semibold))
                    LazyVGrid(columns:[GridItem(.flexible()),GridItem(.flexible()),GridItem(.flexible())],alignment:.leading,spacing:15) {
                        ForEach(Strategy.allCases) { s in Toggle(isOn:Binding(get:{ model.benchmarkStrategies.contains(s) },set:{ if $0 { model.benchmarkStrategies.insert(s) } else { model.benchmarkStrategies.remove(s) } })) { Text("\(s.code) · \(s.title)").font(.system(size:12)) }.toggleStyle(.checkbox).disabled(model.benchmarkRunning || !model.available(s)) }
                    }
                    HStack { if model.benchmarkRunning { Button("停止比较") { model.cancelBenchmark() }.buttonStyle(PrimaryStyle(secondary:true));ProgressView(value:model.benchmarkProgress).frame(width:150);Text(model.benchmarkLabel).font(.system(size:11)).foregroundStyle(Palette.secondary) }
                        else { Button("开始小样本比较") { model.runBenchmark() }.buttonStyle(PrimaryStyle()).disabled(model.benchmarkStrategies.isEmpty || model.busy);Text("最多 2 个计算线程 · 可随时停止").font(.system(size:11)).foregroundStyle(Palette.secondary) };Spacer();if !model.benchmark.isEmpty { Button { model.export(model.benchmark,name:"Nerdle-comparison.json") } label: { Label("导出",systemImage:"square.and.arrow.up") }.buttonStyle(.plain).font(.system(size:12)) } }
                }
            }
            if model.benchmark.isEmpty { Paper { EmptyState(icon:"chart.bar.xaxis",title:"比较结果会显示在这里",detail:"不会自动运行。小样本只用于观察，不能说明全题库表现。已有的大样本结果可在“学习实验”中查看。") }.padding(.top,20) }
            else {
                Paper {
                    VStack(alignment:.leading,spacing:22) {
                        Chart(model.benchmark) { r in BarMark(x:.value("策略",r.strategy.code),y:.value("平均步数",r.average)).foregroundStyle(r.strategy == .expected ? Palette.sage:Palette.purple.opacity(0.7)).cornerRadius(5) }.chartYScale(domain:0...max(5,(model.benchmark.map(\.average).max() ?? 4)+0.5)).frame(height:180)
                        HStack { column("策略",width:nil);column("题数",width:55);column("平均步数",width:75);column("最坏",width:55);column("超过 6 步",width:80);column("毫秒/局",width:85) }.font(.system(size:11)).foregroundStyle(Palette.secondary)
                        ForEach(model.benchmark) { r in HStack { column("\(r.strategy.code) \(r.strategy.title)",width:nil);column("\(r.games)",width:55);column(String(format:"%.3f",r.average),width:75);column("\(r.worst)",width:55);column("\(r.failures)",width:80);column(String(format:"%.1f",r.milliseconds),width:85) }.font(.system(size:13)).monospacedDigit();Divider() }
                    }
                }.padding(.top,20)
            }
        }
    }
    func column(_ text: String,width: CGFloat?) -> some View { Text(text).frame(width:width,alignment:.trailing).frame(maxWidth:width == nil ? .infinity:nil,alignment:width == nil ? .leading:.trailing) }
}
struct LearningView: View {
    @EnvironmentObject var model: AppModel
    var body: some View {
        let summary = ReportStore.summary(length:model.learningLength)
        VStack(alignment:.leading,spacing:0) {
            PageTitle(title:"学习实验",subtitle:"已保存的训练与评测结果。打开此页不会启动训练。") { Picker("长度",selection:$model.learningLength) { Text("8 格").tag(8);Text("10 格").tag(10) }.pickerStyle(.segmented).frame(width:170) }
            if summary.trainingInterrupted { HStack(spacing:10) { Image(systemName:"pause.circle");Text("大规模训练已停止。保留已完成结果，未完成的实验不会显示为已验证。").font(.system(size:12)) }.foregroundStyle(Palette.secondary).padding(16).frame(maxWidth:.infinity,alignment:.leading).background(Palette.empty,in:RoundedRectangle(cornerRadius:12)).padding(.bottom,20) }
            HStack(alignment:.top,spacing:18) {
                learningCard("ML-2","价值网络",value:summary.valueAverage,baseline:summary.valueBaseline,detail:"用自对弈记录学习后续步数，再为数学动作打分。")
                learningCard("ML-3","策略网络",value:summary.policyAverage,baseline:summary.policyBaseline,detail:"先模仿 E4，再通过 PPO 学习信息与猜中机会的取舍。")
                Paper { VStack(alignment:.leading,spacing:15) { Chip(text:"ML-4",color:Palette.purple);Text("纯神经猜测器").font(.system(size:17,weight:.semibold));Text(summary.neuralRate.map { $0.formatted(.percent.precision(.fractionLength(1))) } ?? "尚无结果").font(.system(size:30,weight:.semibold,design:.rounded));Text(summary.neuralGames.map { "\($0) 道验证题 · 六步解出率" } ?? "当前长度的训练尚未完成").font(.system(size:11)).foregroundStyle(Palette.secondary);Text("逐字符生成等式，不枚举候选。作为对照实验，效果明显弱于数学求解。").font(.system(size:12)).foregroundStyle(Palette.secondary).lineSpacing(5) }.frame(maxWidth:.infinity,minHeight:225,alignment:.topLeading) }
            }
            Paper {
                VStack(alignment:.leading,spacing:18) {
                    HStack { Text("ML-1 · 不确定性与后续步数").font(.system(size:17,weight:.semibold));Spacer();Chip(text:"单调回归") }
                    if summary.curvePoints.isEmpty { Text("尚未保存这部分训练结果。").foregroundStyle(Palette.secondary) }
                    else { Chart(Array(summary.curvePoints.enumerated()),id:\.offset) { p in LineMark(x:.value("log₂ 候选数",p.element.0),y:.value("期望后续步数",p.element.1)).foregroundStyle(Palette.sage).lineStyle(StrokeStyle(lineWidth:2.5));PointMark(x:.value("log₂ 候选数",p.element.0),y:.value("期望后续步数",p.element.1)).foregroundStyle(Palette.sage).symbolSize(20) }.chartXAxisLabel("不确定性 · log₂ 候选数").chartYAxisLabel("后续步数").frame(height:190) }
                    Text("学习曲线仅在独立验证题上优于默认曲线时启用。模型保存并不代表超过 E4；这些数值应在同一题集、相同开局库条件下比较。").font(.system(size:11)).foregroundStyle(Palette.secondary).lineSpacing(4)
                }
            }.padding(.top,20)
            if !summary.metrics.isEmpty {
                Paper { VStack(alignment:.leading,spacing:17) { Text("公共测试集 · 从未用于训练的等价类").font(.system(size:16,weight:.semibold));ForEach(summary.metrics) { r in HStack { Text(r.title).frame(maxWidth:.infinity,alignment:.leading);Text(r.book ? "前两手用开局库":"自主决策").foregroundStyle(Palette.secondary).frame(width:118,alignment:.leading);Text("\(r.games) 题").frame(width:65,alignment:.trailing);Text(String(format:"%.3f 步",r.average)).frame(width:90,alignment:.trailing);Text("失败 \(r.failures)").frame(width:70,alignment:.trailing) }.font(.system(size:12)).monospacedDigit() } } }.padding(.top,20)
            }
        }
    }
    func learningCard(_ code: String,_ title: String,value: Double?,baseline: Double?,detail: String) -> some View {
        Paper { VStack(alignment:.leading,spacing:15) { Chip(text:code);Text(title).font(.system(size:17,weight:.semibold));Text(value.map { String(format:"%.3f",$0) } ?? "尚无结果").font(.system(size:30,weight:.semibold,design:.rounded)).monospacedDigit();Text(baseline.map { String(format:"验证集平均步数 · E4 %.3f",$0) } ?? "当前长度的训练尚未完成").font(.system(size:11)).foregroundStyle(Palette.secondary);Text(detail).font(.system(size:12)).foregroundStyle(Palette.secondary).lineSpacing(5) }.frame(maxWidth:.infinity,minHeight:225,alignment:.topLeading) }
    }
}
struct StatisticsView: View {
    @EnvironmentObject var model: AppModel
    @State private var expanded = Set<UUID>()

    private var distribution: [Int] { (1...6).map { model.stats.distribution[safe:$0] ?? 0 } }
    private var recordedWins: Int { distribution.reduce(0,+) }
    private var average: String {
        guard recordedWins > 0 else { return "—" }
        let steps = distribution.enumerated().reduce(0) { $0 + ($1.offset+1)*$1.element }
        return String(format:"%.2f",Double(steps)/Double(recordedWins))
    }
    var body: some View {
        let stats = model.stats,total = stats.completed.count
        VStack(alignment:.leading,spacing:0) {
            PageTitle(title:"我的记录",subtitle:"回看每一次推理，发现自己的进步。") {
                Button { model.export(model.history,name:"Nerdle-history.json") } label: {
                    Label("导出记录",systemImage:"square.and.arrow.up")
                }.buttonStyle(PrimaryStyle(secondary:true)).disabled(model.history.isEmpty)
            }
            Paper {
                HStack(spacing:24) {
                    Metric(title:"完成对局",value:total.formatted())
                    Metric(title:"胜率",value:total == 0 ? "—":String(format:"%.0f%%",Double(stats.won)/Double(total)*100),color:Palette.sage)
                    Metric(title:"当前连胜",value:"\(stats.streak)")
                    Metric(title:"最佳连胜",value:"\(stats.best)")
                }
            }
            Paper {
                VStack(alignment:.leading,spacing:20) {
                    HStack(alignment:.top) {
                        VStack(alignment:.leading,spacing:7) {
                            Text("你的解题节奏").font(.system(size:18,weight:.semibold))
                            Text("成功解出的对局，通常用了几步？").font(.system(size:12)).foregroundStyle(Palette.secondary)
                        }
                        Spacer()
                        VStack(alignment:.trailing,spacing:4) {
                            Text(average).font(.system(size:28,weight:.semibold,design:.rounded)).monospacedDigit().foregroundStyle(Palette.sage)
                            Text("平均解出步数").font(.system(size:10)).foregroundStyle(Palette.secondary)
                        }
                    }
                    if recordedWins == 0 {
                        HStack(spacing:14) {
                            Image(systemName:"chart.bar.xaxis").font(.system(size:25)).foregroundStyle(Palette.sage)
                            VStack(alignment:.leading,spacing:5) {
                                Text("从第一道解出的题开始").font(.system(size:14,weight:.medium))
                                Text("步数分布会随着你的对局逐渐填满。").font(.system(size:12)).foregroundStyle(Palette.secondary)
                            }
                            Spacer()
                        }.padding(22).frame(maxWidth:.infinity,alignment:.leading).background(Palette.empty,in:RoundedRectangle(cornerRadius:12))
                    } else {
                        VStack(spacing:10) {
                            ForEach(1...6,id:\.self) { step in
                                distributionRow(step:step,count:distribution[step-1])
                            }
                        }
                    }
                    Label("\(stats.hints) 局使用过提示 · 统计保存在这台 Mac",systemImage:"internaldrive")
                        .font(.system(size:11)).foregroundStyle(Palette.secondary)
                }
            }.padding(.top,20)
            HStack(alignment:.firstTextBaseline) {
                Text("最近对局").font(.system(size:20,weight:.semibold))
                Spacer()
                Text("最新在前 · 最多保留 50 局").font(.system(size:11)).foregroundStyle(Palette.secondary)
            }.padding(.top,30).padding(.bottom,15)
            if model.history.isEmpty {
                Paper {
                    VStack(spacing:0) {
                        EmptyState(icon:"clock.arrow.circlepath",title:"让第一局成为起点",detail:"完成对局后，可以在这里展开每一步、分享题码，或看机器如何求解。旧版本的统计会继续保留。")
                        Button("去选一道题") { model.destination = .home }.buttonStyle(PrimaryStyle()).padding(.bottom,10)
                    }
                }
            } else {
                LazyVStack(spacing:12) {
                    ForEach(model.history,id:\.puzzle.id) { game in historyCard(game) }
                }
            }
        }
    }
    private func distributionRow(step: Int,count: Int) -> some View {
        let maximum = max(1,distribution.max() ?? 1)
        return HStack(spacing:13) {
            Text("\(step) 步").font(.system(size:12,weight:.medium)).foregroundStyle(Palette.secondary).frame(width:34,alignment:.leading)
            GeometryReader { proxy in
                RoundedRectangle(cornerRadius:5).fill(Palette.empty)
                RoundedRectangle(cornerRadius:5).fill(Palette.sage.opacity(count == maximum ? 1:0.65))
                    .frame(width:count == 0 ? 0:max(6,proxy.size.width*CGFloat(count)/CGFloat(maximum)))
            }.frame(height:20)
            Text(count.formatted()).font(.system(size:12,weight:.semibold,design:.rounded)).monospacedDigit().frame(width:42,alignment:.trailing)
        }.accessibilityElement(children:.ignore).accessibilityLabel("\(step) 步解出，\(count) 局")
    }
    private func historyCard(_ game: GameSession) -> some View {
        Paper(padding:20) {
            DisclosureGroup(isExpanded:Binding(get:{ expanded.contains(game.puzzle.id) },set:{ open in
                if open { expanded.insert(game.puzzle.id) } else { expanded.remove(game.puzzle.id) }
            })) {
                VStack(alignment:.leading,spacing:18) {
                    Divider().padding(.top,16)
                    HStack(alignment:.top,spacing:30) {
                        EquationBoard(length:game.puzzle.length,rows:game.rows,cursor:-1,rowCount:max(1,game.rows.count),size:34)
                            .padding(.leading,22)
                        VStack(alignment:.leading,spacing:9) {
                            Text("本题答案").font(.system(size:11)).foregroundStyle(Palette.secondary)
                            Text(game.puzzle.answer.equationDisplay).font(.system(size:20,weight:.semibold,design:.monospaced)).textSelection(.enabled)
                            Text(game.puzzle.commutative ? "接受交换律等价答案":"精确位置判胜").font(.system(size:11)).foregroundStyle(Palette.secondary)
                            if game.equivalentWin { Chip(text:"通过交换律解出") }
                        }.frame(maxWidth:.infinity,alignment:.leading)
                    }
                    HStack(spacing:16) {
                        Button { model.copy(game.puzzle.shareCode) } label: { Label("复制题码",systemImage:"square.on.square") }
                            .buttonStyle(PrimaryStyle(secondary:true))
                        Button { model.startDemo(puzzle:game.puzzle) } label: { Label("分析这道题",systemImage:"sparkles") }
                            .buttonStyle(PrimaryStyle(secondary:true)).disabled(model.busy || model.benchmarkRunning)
                        Spacer()
                        Text(game.puzzle.shareCode).font(.system(size:10,design:.monospaced)).foregroundStyle(Palette.secondary).textSelection(.enabled)
                    }
                }
            } label: {
                HStack(spacing:15) {
                    Image(systemName:game.status == .won ? "checkmark":"minus")
                        .font(.system(size:15,weight:.semibold)).foregroundStyle(game.status == .won ? Palette.sage:Palette.purple)
                        .frame(width:37,height:37).background(game.status == .won ? Palette.sageLight:Palette.purpleLight,in:RoundedRectangle(cornerRadius:11))
                    VStack(alignment:.leading,spacing:6) {
                        Text(game.puzzle.title).font(.system(size:14,weight:.semibold)).foregroundStyle(Palette.ink)
                        Text("\(game.puzzle.length) 格 · \(game.status == .won ? "已解出":"未解出")\(game.usedHint ? " · 使用提示":"")")
                            .font(.system(size:11)).foregroundStyle(Palette.secondary)
                    }
                    Spacer()
                    Text("\(game.rows.count)/6").font(.system(size:20,weight:.semibold,design:.rounded)).monospacedDigit().foregroundStyle(Palette.ink)
                        .padding(.trailing,12)
                }
            }.tint(Palette.sage)
        }
    }
}
struct HelpView: View {
    @EnvironmentObject var model: AppModel
    var body: some View {
        VStack(alignment:.leading,spacing:0) {
            PageTitle(title:"规则与设置",subtitle:"熟悉规则之后，把注意力留给等式。") { Chip(text:"六次机会，无限思路") }
            HStack(alignment:.top,spacing:20) {
                VStack(spacing:20) {
                    Paper {
                        VStack(alignment:.leading,spacing:23) {
                            Label("怎么玩",systemImage:"book.closed").font(.system(size:19,weight:.semibold))
                            rule("01","一个成立的等式","默认 10 格，经典模式 8 格，也可挑战 5–10 格的自定义题。共有六次机会，每次提交都要满足四则运算与运算优先级。")
                            rule("02","读懂每次颜色反馈","绿：字符与位置都对。紫：存在但位置不对。灰：不存在，或这个字符的次数已用完。重复字符先标绿，再按剩余数量标紫。")
                            rule("03","数字与交换律","数字没有前导零，左侧不能出现单独的 0，右侧为非负整数。中间结果可以是负数或分数。开启交换律后，加法项或乘法因子仅交换顺序也算猜中。")
                            rule("04","分享和继续","题码以 NB- 开头。同一天、相同长度的每日题在各端一致。游戏与草稿自动保存，重新打开即可继续；完成的最近 50 局可在“我的记录”中回看。")
                        }.frame(maxWidth:.infinity,alignment:.leading)
                    }
                    Paper {
                        VStack(alignment:.leading,spacing:18) {
                            Label("键盘与编辑",systemImage:"keyboard").font(.system(size:18,weight:.semibold))
                            keyboardRow("0–9  + − * / =","输入等式，* / 对应 × ÷")
                            keyboardRow("←  →","移动光标，也可点击格子定位")
                            keyboardRow("Home / End","移到开头或末尾")
                            keyboardRow("⌫ / Fn ⌫","删除光标前 / 后的字符")
                            keyboardRow("⌘ V","粘贴并替换当前草稿")
                            keyboardRow("Control U","清空这一行，重新输入")
                            keyboardRow("Return","提交猜测，错误等式不扣次数")
                            keyboardRow("R / Return","一局结束后，开下一道随机题")
                            Text("机器解题").font(.system(size:12,weight:.semibold)).padding(.top,6)
                            keyboardRow("R","换一道新题重新演示")
                            keyboardRow("Return","走下一步；演示结束后开新题")
                            keyboardRow("空格","自动演示 / 暂停")
                            keyboardRow("←  →","查看上一步 / 下一步的分析")
                            Text("粘贴会识别空格、全角数字和 × ÷ −。内容过长或包含其他字符时，会保留原草稿并提示修改。")
                                .font(.system(size:11)).foregroundStyle(Palette.secondary).lineSpacing(5).padding(.top,3)
                        }
                    }
                }.frame(maxWidth:.infinity)
                VStack(spacing:20) {
                    Paper {
                        VStack(alignment:.leading,spacing:21) {
                            Label("偏好设置",systemImage:"slider.horizontal.3").font(.system(size:18,weight:.semibold))
                            Toggle("接受交换律等价答案",isOn:$model.commutative).toggleStyle(.switch)
                            Text("对新对局和新辅助记录生效，正在进行的会话保留原规则。").font(.system(size:11)).foregroundStyle(Palette.secondary).lineSpacing(4)
                            Divider()
                            Toggle("界面过渡动画",isOn:$model.useAnimations).toggleStyle(.switch)
                            Divider()
                            VStack(alignment:.leading,spacing:10) {
                                Text("提示与演示的默认策略").font(.system(size:12,weight:.medium))
                                Picker("策略",selection:$model.strategy) { ForEach(Strategy.allCases) { s in Text("\(s.code) · \(s.title)").tag(s).disabled(!model.available(s)) } }.labelsHidden()
                                Text(model.strategy.detail).font(.system(size:11)).foregroundStyle(Palette.secondary).lineSpacing(4)
                            }
                            Divider()
                            Label("浅色界面",systemImage:"sun.max").font(.system(size:12,weight:.medium))
                            Text("暖白背景与清晰反馈色，独立于系统深浅色设置。").font(.system(size:11)).foregroundStyle(Palette.secondary).lineSpacing(4)
                        }.font(.system(size:13))
                    }
                    Paper {
                        VStack(alignment:.leading,spacing:15) {
                            Label("安心在本地玩",systemImage:"internaldrive").font(.system(size:15,weight:.semibold)).foregroundStyle(Palette.sage)
                            Text("对局、草稿与统计保存在这台 Mac。日常玩法无需联网；只有点击生成官方 Pro 链接时，才会发送当前等式。").font(.system(size:12)).foregroundStyle(Palette.secondary).lineSpacing(5)
                            Divider()
                            Text("求解计算最多使用两个线程。策略比较和自主学习都由你手动开始；自主学习占用的核数在“自主学习”页选择，默认 2 核。官网演示只在你点击开始时控制 Chrome。").font(.system(size:11)).foregroundStyle(Palette.secondary).lineSpacing(5)
                        }.frame(maxWidth:.infinity,alignment:.leading)
                    }
                }.frame(width:310)
            }
        }.onChange(of:model.commutative) { model.saveSettings() }.onChange(of:model.useAnimations) { model.saveSettings() }.onChange(of:model.strategy) { model.saveSettings() }
    }
    private func rule(_ number: String,_ title: String,_ detail: String) -> some View {
        HStack(alignment:.top,spacing:15) {
            Text(number).font(.system(size:12,weight:.semibold,design:.monospaced)).foregroundStyle(Palette.sage)
                .frame(width:30,height:30).background(Palette.sageLight,in:RoundedRectangle(cornerRadius:9))
            VStack(alignment:.leading,spacing:8) {
                Text(title).font(.system(size:15,weight:.semibold))
                Text(detail).font(.system(size:12)).foregroundStyle(Palette.secondary).lineSpacing(6)
            }
        }
    }
    private func keyboardRow(_ keys: String,_ detail: String) -> some View {
        HStack(alignment:.center,spacing:14) {
            Text(keys).font(.system(size:10,weight:.medium,design:.monospaced)).foregroundStyle(Palette.ink)
                .frame(width:122).frame(minHeight:28).background(Palette.empty,in:RoundedRectangle(cornerRadius:6))
            Text(detail).font(.system(size:12)).foregroundStyle(Palette.secondary).frame(maxWidth:.infinity,alignment:.leading)
        }
    }
}
