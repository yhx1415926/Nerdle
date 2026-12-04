import SwiftUI
import Charts
import NerdleKit

struct TrainingView: View {
    @EnvironmentObject var training: TrainingModel
    @Environment(\.compactLayout) private var compact
    var body: some View {
        VStack(alignment:.leading,spacing:0) {
            PageTitle(title:"自主学习",subtitle:"学习器从零开始，自己出题、自己猜，边玩边学。训练在后台持续进行。") {
                HStack(spacing:14) {
                    HStack(spacing:8) {
                        Image(systemName:"cpu").foregroundStyle(Palette.sage)
                        Text("训练使用 \(training.cores) 核").font(.system(size:12,weight:.medium)).monospacedDigit()
                        Stepper("",value:$training.cores,in:1...LearningEngine.processorCount).labelsHidden()
                        Text("共 \(LearningEngine.processorCount) 核").font(.system(size:11)).foregroundStyle(Palette.secondary)
                    }.padding(.horizontal,12).padding(.vertical,8).background(.white,in:RoundedRectangle(cornerRadius:10)).overlay(RoundedRectangle(cornerRadius:10).stroke(Palette.border))
                    Button(training.anyRunning ? "全部暂停":"全部开始") { training.setAll(!training.anyRunning) }.buttonStyle(PrimaryStyle(secondary:training.anyRunning)).disabled(!training.ready || training.records.isEmpty)
                }
            }
            if !training.note.isEmpty {
                HStack { Image(systemName:"exclamationmark.circle");Text(training.note);Spacer();Button { training.note = "" } label:{ Image(systemName:"xmark") }.buttonStyle(.plain) }.font(.system(size:12)).foregroundStyle(Palette.amber).padding(12).background(Palette.empty,in:RoundedRectangle(cornerRadius:10)).padding(.bottom,16)
            }
            if !training.ready {
                Paper { VStack(spacing:14) { ProgressView();Text("正在准备题库与学习器…").font(.system(size:13)).foregroundStyle(Palette.secondary) }.frame(maxWidth:.infinity,minHeight:240) }
            } else {
                let layout = compact ? AnyLayout(VStackLayout(alignment:.leading,spacing:20)) : AnyLayout(HStackLayout(alignment:.top,spacing:20))
                layout {
                    VStack(spacing:12) {
                        ForEach(training.records) { r in LearnerCard(record:r) }
                        HStack(spacing:10) {
                            Button { training.newCustom() } label:{ Label("自定义学习器",systemImage:"plus") }.buttonStyle(PrimaryStyle(secondary:true))
                            Menu {
                                Picker("长度",selection:$training.presetLength) { ForEach(5...8,id:\.self) { Text("\($0) 格").tag($0) } }
                                Button("添加 4 个预设学习器") { Task { await training.addPresets() } }
                            } label:{ Label("预设",systemImage:"square.stack") }.menuStyle(.borderlessButton).frame(width:90)
                        }.frame(maxWidth:.infinity,alignment:.leading)
                    }.frame(width:compact ? nil:380)
                    EpisodePanel().frame(maxWidth:.infinity)
                }
                ProgressCharts().padding(.top,20)
            }
        }
        .background(KeyCapture { key in if key == "space" || key == "right" { training.advance() } })
        .onAppear { training.visible = true;Task { await training.restore() } }
        .onDisappear { training.visible = false }
        .sheet(item:$training.editor) { r in LearnerEditor(draft:r).environmentObject(training) }
    }
}

struct LearnerCard: View {
    @EnvironmentObject var training: TrainingModel
    let record: LearnerRecord
    @State private var confirmDelete = false
    var body: some View {
        let s = training.stats[record.id] ?? LearnerStats()
        let selected = training.selected == record.id
        VStack(alignment:.leading,spacing:12) {
            HStack(spacing:8) {
                Circle().fill(s.running ? Palette.sage:Palette.absent).frame(width:8,height:8)
                Text(record.name).font(.system(size:14,weight:.semibold)).lineLimit(1)
                Spacer()
                Chip(text:"\(record.config.algorithm.code) · \(record.config.length) 格",color:record.builtin ? Palette.sage:Palette.purple)
            }
            HStack(spacing:0) {
                stat("局数",s.episodes.formatted())
                stat("速度",s.running ? String(format:"%.0f 局/秒",s.perSecond):"暂停")
                stat("胜率",s.window > 0 ? s.winRate.formatted(.percent.precision(.fractionLength(0))):"—")
                stat("平均步数",s.averageGuesses > 0 ? String(format:"%.2f",s.averageGuesses):"—")
            }
            HStack(spacing:8) {
                Button { training.toggle(record.id) } label:{ Label(s.running ? "暂停":"训练",systemImage:s.running ? "pause.fill":"play.fill") }.buttonStyle(.borderless)
                Button { training.reset(record.id) } label:{ Label("清零",systemImage:"arrow.counterclockwise") }.buttonStyle(.borderless).help("回到零权重并清空统计")
                Spacer()
                if record.config.algorithm == .qlearn || record.config.epsilonStart > 0 { Text(String(format:"ε %.2f",s.epsilon)).font(.system(size:10)).monospacedDigit().foregroundStyle(Palette.secondary) }
                Button { confirmDelete = true } label:{ Image(systemName:"trash") }.buttonStyle(.borderless).foregroundStyle(Palette.secondary).help("删除这个学习器")
            }.font(.system(size:12))
        }
        .padding(16).background(.white,in:RoundedRectangle(cornerRadius:14))
        .overlay(RoundedRectangle(cornerRadius:14).stroke(selected ? Palette.sage:Palette.border,lineWidth:selected ? 2:1))
        .contentShape(RoundedRectangle(cornerRadius:14)).onTapGesture { training.selected = record.id }
        .confirmationDialog("删除“\(record.name)”？",isPresented:$confirmDelete) { Button("删除",role:.destructive) { training.delete(record.id) } } message:{ Text("学到的权重和统计会一起删除。") }
        .accessibilityElement(children:.contain).accessibilityAddTraits(selected ? .isSelected:[])
    }
    func stat(_ title: String,_ value: String) -> some View {
        VStack(alignment:.leading,spacing:4) { Text(title).font(.system(size:10)).foregroundStyle(Palette.secondary);Text(value).font(.system(size:13,weight:.semibold,design:.rounded)).monospacedDigit() }.frame(maxWidth:.infinity,alignment:.leading)
    }
}

struct EpisodePanel: View {
    @EnvironmentObject var training: TrainingModel
    var body: some View {
        Paper {
            VStack(alignment:.leading,spacing:18) {
                if let record = training.record(training.selected) {
                    HStack(alignment:.firstTextBaseline) {
                        VStack(alignment:.leading,spacing:5) {
                            Text(record.name).font(.system(size:17,weight:.semibold))
                            Text(record.config.algorithm.detail).font(.system(size:11)).foregroundStyle(Palette.secondary).lineSpacing(3)
                        }
                        Spacer()
                        if let p = training.player { Chip(text:"第 \(p.episode.episode.formatted()) 局训练",color:Palette.purple) }
                    }
                    if let p = training.player {
                        EquationBoard(length:p.episode.length,rows:p.rows,draft:p.draft,cursor:-1,rowCount:max(6,record.config.maxRows),size:40)
                            .frame(maxWidth:.infinity).animation(.easeOut(duration:0.15),value:p.shownRows)
                        if p.finished {
                            Text(p.episode.won ? "\(p.episode.rows.count) 步解出 · \(p.episode.answer.equationDisplay)":"\(p.episode.rows.count) 次机会用完 · 答案 \(p.episode.answer.equationDisplay)")
                                .font(.system(size:13,weight:.medium)).foregroundStyle(p.episode.won ? Palette.sage:Palette.amber)
                        }
                        StepTable(steps:Array(p.episode.steps.prefix(p.finished ? p.episode.steps.count : p.shownRows)),total:p.episode.totalReturn,finished:p.finished)
                        HStack(spacing:10) {
                            Image(systemName:"keyboard")
                            Text(p.finished ? "播放完毕 · 按 空格 或 → 播放这个学习器最新的训练局" : "正在以人类速度回放 · 按 空格 或 → 跳到结尾")
                            Spacer()
                            Button(p.finished ? "播放最新一局":"跳到结尾") { training.advance() }.buttonStyle(.borderless)
                        }.font(.system(size:11)).foregroundStyle(Palette.secondary)
                    } else {
                        EmptyState(icon:"brain",title:"还没有训练局",detail:training.isRunning(record.id) ? "第一批训练局完成后会自动开始回放。" : "点击左侧“训练”或上方“全部开始”。学习器从零开始，最初的猜测几乎是随机的。")
                    }
                } else {
                    EmptyState(icon:"brain",title:"没有学习器",detail:"添加预设学习器，或按自己的规则新建一个。")
                }
            }.frame(maxWidth:.infinity,alignment:.leading)
        }
    }
}

struct StepTable: View {
    let steps: [TrainingStep]
    let total: Double
    let finished: Bool
    var body: some View {
        VStack(spacing:0) {
            HStack(spacing:6) { Text("步").frame(width:24,alignment:.leading);Text("候选").frame(maxWidth:.infinity,alignment:.leading);Text("动作").frame(width:40,alignment:.trailing);Text("选中概率").frame(width:64,alignment:.trailing);Text("奖励").frame(width:52,alignment:.trailing);Text("来源").frame(width:110,alignment:.trailing) }
                .font(.system(size:10)).foregroundStyle(Palette.secondary).padding(.bottom,8)
            ForEach(steps) { s in
                HStack(spacing:6) {
                    Text("\(s.id+1)").frame(width:24,alignment:.leading)
                    Text("\(s.before.formatted()) → \(s.after.formatted())").frame(maxWidth:.infinity,alignment:.leading)
                    Text("\(s.actions)").frame(width:40,alignment:.trailing)
                    Text(s.probability.formatted(.percent.precision(.fractionLength(0)))).frame(width:64,alignment:.trailing)
                    Text(String(format:"%+.1f",s.reward)).frame(width:52,alignment:.trailing)
                    Text(s.expert ?? (s.explored ? "随机探索":"学到的选择")).foregroundStyle(s.explored ? Palette.amber:Palette.secondary).frame(width:110,alignment:.trailing).lineLimit(1)
                }.font(.system(size:11)).monospacedDigit().padding(.vertical,5)
            }
            if finished { HStack { Spacer();Text(String(format:"整局回报 %+.1f",total)).font(.system(size:11,weight:.medium)).monospacedDigit() }.padding(.top,4) }
        }
    }
}

struct ProgressCharts: View {
    @EnvironmentObject var training: TrainingModel
    var body: some View {
        Paper {
            VStack(alignment:.leading,spacing:16) {
                HStack { Text("学习曲线").font(.system(size:16,weight:.semibold));Spacer();Text("最近 200 局的滑动统计").font(.system(size:11)).foregroundStyle(Palette.secondary) }
                let series = training.records.flatMap { r in (training.curves[r.id] ?? []).map { (r.name,$0) } }
                if series.isEmpty { Text("开始训练后显示胜率与平均步数的变化。").font(.system(size:12)).foregroundStyle(Palette.secondary).frame(maxWidth:.infinity,minHeight:120) }
                else {
                    HStack(spacing:24) {
                        chart("六步内胜率",series.map { ($0.0,$0.1.episode,$0.1.winRate) },percent:true)
                        chart("获胜局平均步数",series.filter { $0.1.averageGuesses > 0 }.map { ($0.0,$0.1.episode,$0.1.averageGuesses) },percent:false)
                    }
                }
            }
        }
    }
    func chart(_ title: String,_ points: [(String,Int,Double)],percent: Bool) -> some View {
        VStack(alignment:.leading,spacing:8) {
            Text(title).font(.system(size:12,weight:.medium))
            Chart(Array(points.enumerated()),id:\.offset) { item in
                LineMark(x:.value("训练局数",item.element.1),y:.value(title,item.element.2)).foregroundStyle(by:.value("学习器",item.element.0)).interpolationMethod(.monotone)
            }.chartYScale(domain:.automatic(includesZero:percent)).chartXAxisLabel("训练局数").frame(height:200)
        }.frame(maxWidth:.infinity)
    }
}

struct LearnerEditor: View {
    @EnvironmentObject var training: TrainingModel
    @Environment(\.dismiss) private var dismiss
    @State var draft: LearnerRecord
    var body: some View {
        VStack(alignment:.leading,spacing:0) {
            HStack { Text("新建自定义学习器").font(.system(size:20,weight:.bold));Spacer();Chip(text:"从零开始训练",color:Palette.purple) }.padding(.bottom,18)
            ScrollView {
                VStack(alignment:.leading,spacing:20) {
                    section("基本") {
                        TextField("名称（可留空）",text:$draft.name).textFieldStyle(.roundedBorder)
                        Picker("算法",selection:algorithm) { ForEach(LearnAlgorithm.allCases) { Text($0.title).tag($0) } }.pickerStyle(.segmented)
                        Text(draft.config.algorithm.detail).font(.system(size:11)).foregroundStyle(Palette.secondary)
                        Picker("题目长度",selection:$draft.config.length) { ForEach(5...8,id:\.self) { Text("\($0) 格").tag($0) } }.pickerStyle(.segmented)
                        Stepper("每局行数 \(draft.config.maxRows)",value:$draft.config.maxRows,in:1...10)
                        Toggle("交换律等价也算猜中",isOn:$draft.config.commutative)
                    }
                    section("奖励规则") {
                        slider("猜中奖励",\.rewardWin,0...50,"%+.1f")
                        slider("每步代价",\.rewardStep,-5...0,"%+.2f")
                        slider("失败惩罚",\.rewardLoss,-50...0,"%+.1f")
                        slider("信息奖励（每 bit）",\.rewardInfo,0...3,"%.2f")
                        slider("折扣 γ",\.gamma,0...1,"%.2f")
                        Text("每步奖励 = 每步代价 + 信息奖励 × log₂(猜前候选 ÷ 猜后候选)；结束时再加猜中奖励或失败惩罚。").font(.system(size:10)).foregroundStyle(Palette.secondary)
                    }
                    if draft.config.algorithm != .ucb {
                        section("可见特征") {
                            LazyVGrid(columns:[GridItem(.flexible()),GridItem(.flexible()),GridItem(.flexible())],alignment:.leading,spacing:8) {
                                ForEach(0..<LearnerConfig.featureCount,id:\.self) { i in Toggle(LearnerConfig.featureTitle(i),isOn:feature(i)).toggleStyle(.checkbox).font(.system(size:12)) }
                            }
                        }
                    }
                    section("超参数") {
                        switch draft.config.algorithm {
                        case .qlearn:
                            slider("学习率",\.learningRate,0.0005...0.1,"%.4f")
                            slider("初始探索 ε",\.epsilonStart,0...1,"%.2f");slider("最终探索 ε",\.epsilonEnd,0...0.5,"%.2f")
                            Stepper("ε 衰减局数 \(draft.config.epsilonDecay)",value:$draft.config.epsilonDecay,in:0...100000,step:500)
                        case .reinforce:
                            slider("学习率",\.learningRate,0.0005...0.2,"%.4f");slider("softmax 温度",\.temperature,0.1...5,"%.2f")
                            Stepper("隐层单元 \(draft.config.hidden)（0 = 线性）",value:$draft.config.hidden,in:0...32,step:4)
                            slider("额外随机探索",\.epsilonStart,0...0.5,"%.2f")
                        case .cem:
                            Stepper("种群 \(draft.config.population)",value:$draft.config.population,in:2...64)
                            Stepper("精英 \(draft.config.elite)",value:$draft.config.elite,in:1...max(1,draft.config.population))
                            Stepper("每个体评估 \(draft.config.cemGames) 局",value:$draft.config.cemGames,in:1...64)
                            slider("初始标准差",\.cemSigma,0.05...5,"%.2f")
                        case .ucb:
                            slider("探索系数 c",\.ucbC,0...20,"%.1f");slider("随机专家概率",\.epsilonStart,0...0.5,"%.2f")
                        }
                        Stepper("每步动作集合 \(draft.config.actions) 个猜测",value:$draft.config.actions,in:2...64,step:2)
                        if draft.config.algorithm != .cem { Stepper("每次更新 \(draft.config.batch) 局",value:$draft.config.batch,in:1...256) }
                    }
                }.padding(.trailing,10)
            }
            HStack { Spacer();Button("取消") { dismiss() }.keyboardShortcut(.cancelAction)
                Button("创建并从零开始") { let d = draft;Task { await training.add(name:d.name,config:d.config);dismiss() } }.buttonStyle(PrimaryStyle()).keyboardShortcut(.defaultAction).disabled(draft.config.validated() == nil)
            }.padding(.top,16)
        }.padding(26).frame(width:620,height:720).font(.system(size:12))
    }
    private var algorithm: Binding<LearnAlgorithm> {
        Binding { draft.config.algorithm } set:{ a in
            // Switching algorithm starts from that algorithm's defaults but keeps the reward rules and length.
            var c = LearnerConfig.preset(a,length:draft.config.length)
            c.rewardWin = draft.config.rewardWin;c.rewardStep = draft.config.rewardStep;c.rewardLoss = draft.config.rewardLoss;c.rewardInfo = draft.config.rewardInfo
            c.features = draft.config.features;c.maxRows = draft.config.maxRows;c.commutative = draft.config.commutative
            draft.config = c
        }
    }
    private func feature(_ i: Int) -> Binding<Bool> {
        Binding { draft.config.features & (1 << UInt32(i)) != 0 } set:{ on in if on { draft.config.features |= 1 << UInt32(i) } else { draft.config.features &= ~(1 << UInt32(i)) } }
    }
    private func slider(_ title: String,_ key: WritableKeyPath<LearnerConfig,Float>,_ range: ClosedRange<Double>,_ format: String) -> some View {
        HStack {
            Text(title).frame(width:130,alignment:.leading)
            Slider(value:Binding { Double(draft.config[keyPath:key]) } set:{ draft.config[keyPath:key] = Float($0) },in:range)
            Text(String(format:format,draft.config[keyPath:key])).monospacedDigit().frame(width:58,alignment:.trailing)
        }
    }
    private func section<C:View>(_ title: String,@ViewBuilder _ content: () -> C) -> some View {
        VStack(alignment:.leading,spacing:10) { Text(title).font(.system(size:13,weight:.semibold)).foregroundStyle(Palette.sage);content() }
    }
}
