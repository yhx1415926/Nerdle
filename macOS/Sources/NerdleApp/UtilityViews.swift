import SwiftUI
import Charts
import NerdleKit

struct BenchmarkView: View {
    @EnvironmentObject var model: AppModel
    var body: some View {
        VStack(alignment:.leading,spacing:0) {
            PageTitle(title:"策略比较",subtitle:"在同一批小样本题目上，比较不同解题思路。") {
                HStack { Picker("长度",selection:$model.length) { Text("8 格").tag(8);Text("10 格").tag(10) }.frame(width:95);Picker("数量",selection:$model.benchmarkSample) { ForEach([10,25,50,100],id:\.self) { n in Text("\(n) 题").tag(n) } }.frame(width:105) }.labelsHidden().disabled(model.benchmarkRunning)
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
    var body: some View {
        let stats = model.stats,total = model.stats.completed.count
        VStack(alignment:.leading,spacing:0) {
            PageTitle(title:"我的记录",subtitle:"留在这台 Mac 上的每一次推理。") { EmptyView() }
            Paper { HStack { Metric(title:"完成对局",value:"\(total)");Metric(title:"胜率",value:total == 0 ? "—":String(format:"%.0f%%",Double(stats.won)/Double(total)*100),color:Palette.sage);Metric(title:"当前连胜",value:"\(stats.streak)");Metric(title:"最佳连胜",value:"\(stats.best)") } }
            Paper { VStack(alignment:.leading,spacing:22) { Text("解出时的步数").font(.system(size:17,weight:.semibold));Chart(1...6,id:\.self) { i in BarMark(x:.value("步数",i),y:.value("对局数",stats.distribution[i])).foregroundStyle(Palette.sage.opacity(0.75)).cornerRadius(6) }.chartYScale(domain:0...max(1,(stats.distribution.max() ?? 0))).frame(height:240);Text("其中 \(stats.hints) 局使用过提示。记录与终端版分别保存，重启应用可继续上局。").font(.system(size:12)).foregroundStyle(Palette.secondary) } }.padding(.top,20)
        }
    }
}
struct HelpView: View {
    @EnvironmentObject var model: AppModel
    var body: some View {
        VStack(alignment:.leading,spacing:0) {
            PageTitle(title:"规则与设置",subtitle:"把注意力留给等式。") { EmptyView() }
            HStack(alignment:.top,spacing:20) {
                Paper { VStack(alignment:.leading,spacing:22) {
                    Text("怎么玩").font(.system(size:20,weight:.semibold))
                    rule("01","一个成立的等式","默认 10 格，经典模式 8 格；共有六次机会。每次提交都要满足四则运算与运算优先级。")
                    rule("02","读懂每次颜色反馈","绿：字符与位置都对。紫：存在但位置不对。灰：不存在，或这个字符的次数已用完。重复字符先标绿，再按剩余数量标紫。")
                    rule("03","数字与交换律","数字没有前导零，左侧不能出现单独的 0，右侧为非负整数。中间结果可以是负数或分数。开启交换律后，加法项或乘法因子仅交换顺序也算猜中。")
                    rule("04","分享和继续","题码以 NB- 开头。同一天、相同长度的每日题在各端一致。游戏会自动保存，重新打开后可继续。")
                    Divider();Text("键盘操作").font(.system(size:14,weight:.semibold));Text("数字、+ − * / = 输入等式；Enter 提交，Backspace 删除。也可以直接点击屏幕键盘。").font(.system(size:13)).foregroundStyle(Palette.secondary).lineSpacing(5)
                } }.frame(maxWidth:.infinity)
                Paper { VStack(alignment:.leading,spacing:23) {
                    Text("偏好设置").font(.system(size:20,weight:.semibold))
                    Toggle("接受交换律等价答案",isOn:$model.commutative).toggleStyle(.switch)
                    Text("对新对局和新辅助记录生效，正在进行的会话保留原规则。").font(.system(size:11)).foregroundStyle(Palette.secondary)
                    Toggle("界面过渡动画",isOn:$model.useAnimations).toggleStyle(.switch)
                    VStack(alignment:.leading,spacing:10) { Text("提示与演示的默认策略").font(.system(size:12));Picker("策略",selection:$model.strategy) { ForEach(Strategy.allCases) { s in Text("\(s.code) · \(s.title)").tag(s).disabled(!model.available(s)) } }.labelsHidden();Text(model.strategy.detail).font(.system(size:11)).foregroundStyle(Palette.secondary) }
                    Divider();Label("浅色界面",systemImage:"sun.max").font(.system(size:13));Text("暖白背景与柔和反馈色，独立于系统深浅色设置。").font(.system(size:11)).foregroundStyle(Palette.secondary)
                    Divider();Text("计算与隐私").font(.system(size:14,weight:.semibold));Text("不自动训练或评测；计算最多使用两个线程。策略比较默认小样本，并可中止。除点击生成官方 Pro 链接外，日常玩法均在本地完成。").font(.system(size:12)).foregroundStyle(Palette.secondary).lineSpacing(5)
                }.font(.system(size:13)) }.frame(width:310)
            }
        }.onChange(of:model.commutative) { model.saveSettings() }.onChange(of:model.useAnimations) { model.saveSettings() }.onChange(of:model.strategy) { model.saveSettings() }
    }
    func rule(_ number: String,_ title: String,_ detail: String) -> some View { HStack(alignment:.top,spacing:16) { Text(number).font(.system(size:12,weight:.semibold,design:.monospaced)).foregroundStyle(Palette.sage).padding(.top,3);VStack(alignment:.leading,spacing:9) { Text(title).font(.system(size:15,weight:.semibold));Text(detail).font(.system(size:13)).foregroundStyle(Palette.secondary).lineSpacing(6) } } }
}
