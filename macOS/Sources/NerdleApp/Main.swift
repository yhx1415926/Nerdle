import SwiftUI
import AppKit
import NerdleKit

/// Quit with the last window, so the app can always be opened again normally (state is saved on quit).
final class AppDelegate: NSObject, NSApplicationDelegate {
    func applicationShouldTerminateAfterLastWindowClosed(_ sender: NSApplication) -> Bool { true }
}
@main struct NerdleDesktopApp: App {
    @NSApplicationDelegateAdaptor(AppDelegate.self) private var delegate
    @StateObject private var model = AppModel()
    @StateObject private var training = TrainingModel()
    @StateObject private var web = WebDemoModel()
    var body: some Scene {
        WindowGroup("Nerdle") {
            RootView().environmentObject(model).environmentObject(training).environmentObject(web).frame(minWidth:1100,minHeight:720).preferredColorScheme(.light)
                .task { NSApp.appearance = NSAppearance(named:.aqua);model.warm() }
        }.defaultSize(width:1340,height:900).windowResizability(.contentMinSize)
        .commands {
            CommandGroup(replacing:.newItem) {
                Button("随机一题") { model.start() }.keyboardShortcut("n").disabled(model.busy)
                Button("每日一题") { model.start(daily:true) }.keyboardShortcut("d").disabled(model.busy)
                Button("输入分享码…") { model.openEditor(.share) }.keyboardShortcut("o").disabled(model.busy)
            }
            CommandMenu("对局") {
                Button("粘贴等式") { model.pasteInput() }.keyboardShortcut("v",modifiers:[.command,.shift])
                    .disabled(model.destination != .game || model.game?.status != .playing || model.busy || model.editor != nil)
            }
        }
    }
}
struct RootView: View {
    @EnvironmentObject var model: AppModel
    var body: some View {
        GeometryReader { geometry in
        HStack(spacing:0) {
            VStack(alignment:.leading,spacing:28) {
                HStack(spacing:10) {
                    ZStack { RoundedRectangle(cornerRadius:12).fill(Palette.sage);Image(systemName:"equal").font(.system(size:24,weight:.medium)).foregroundStyle(.white) }.frame(width:42,height:42)
                    VStack(alignment:.leading,spacing:3) { Text("NERDLE").font(.system(size:17,weight:.bold,design:.rounded)).tracking(2);Text("一个等式，六次机会").font(.system(size:10)).foregroundStyle(Palette.secondary) }
                }.padding(.top,15)
                VStack(alignment:.leading,spacing:7) {
                    navigationLabel("开始探索")
                    ForEach([Destination.home,.game,.solver,.assistant,.web]) { navigationItem($0) }
                    navigationLabel("数据与学习").padding(.top,18)
                    ForEach([Destination.training,.benchmark,.learning,.statistics]) { navigationItem($0) }
                }
                Spacer()
                navigationItem(.help)
                VStack(alignment:.leading,spacing:8) { HStack(spacing:6) { Circle().fill(Palette.sage).frame(width:6,height:6);Text("本地运行").font(.system(size:11,weight:.medium)) };Text("题目与对局保存在这台 Mac\n日常玩法无需联网").font(.system(size:10)).lineSpacing(4).foregroundStyle(Palette.secondary) }
            }.padding(20).frame(width:210).background(Palette.sidebar)
            Divider().overlay(Palette.border)
            VStack(spacing:0) {
                ScrollView {
                    Group {
                        switch model.destination {
                        case .home: HomeView()
                        case .game: GameView()
                        case .solver: SolverView()
                        case .assistant: AssistantView()
                        case .benchmark: BenchmarkView()
                        case .training: TrainingView()
                        case .web: WebDemoView()
                        case .learning: LearningView()
                        case .statistics: StatisticsView()
                        case .help: HelpView()
                        }
                    }.frame(maxWidth:1160).padding(28).frame(maxWidth:.infinity)
                }
                if model.busy || !model.note.isEmpty {
                    HStack(spacing:10) { if model.busy { ProgressView().controlSize(.small);Text("正在准备…") } else { Image(systemName:model.noteIsError ? "exclamationmark.circle":"checkmark.circle");Text(model.note) };Spacer();if !model.busy { Button { model.note = "" } label:{ Image(systemName:"xmark") }.buttonStyle(.plain) } }.font(.system(size:12)).foregroundStyle(model.noteIsError ? Palette.amber:Palette.sage).padding(.horizontal,32).frame(minHeight:43).background(.white).overlay(alignment:.top) { Rectangle().fill(Palette.border).frame(height:1) }
                }
            }.background(Palette.background)
        }.environment(\.compactLayout,geometry.size.width < 1260)
        .foregroundStyle(Palette.ink).sheet(item:$model.editor) { mode in PuzzleEditor(mode:mode).environmentObject(model) }
            .sheet(isPresented:$model.showDifficulty) { DifficultyPicker().environmentObject(model) }
        }
    }
    func navigationLabel(_ title: String) -> some View {
        Text(title).font(.system(size:10,weight:.medium)).tracking(1.5).foregroundStyle(Palette.secondary).padding(.leading,14).padding(.bottom,5)
    }
    func navigationItem(_ destination: Destination) -> some View {
        let selected = model.destination == destination
        return Button {
            model.destination = destination;model.note = ""
            if destination != .solver { model.stopPlayback() }
        } label: {
            HStack(spacing:12) {
                Image(systemName:destination.icon).font(.system(size:16)).frame(width:20)
                Text(destination.title).font(.system(size:13,weight:selected ? .semibold:.regular))
                Spacer()
                if selected { Circle().fill(Palette.sage).frame(width:5,height:5) }
            }.padding(.horizontal,14).frame(height:43)
                .foregroundStyle(selected ? Palette.sage:Palette.secondary)
                .background(selected ? Color.white:.clear,in:RoundedRectangle(cornerRadius:11))
                .shadow(color:Palette.ink.opacity(selected ? 0.04:0),radius:5,y:2)
                .contentShape(Rectangle())
        }.buttonStyle(.plain).accessibilityAddTraits(selected ? .isSelected:[])
    }
}
struct ModeControls: View {
    @EnvironmentObject var model: AppModel
    var body: some View {
        HStack(spacing:12) {
            Picker("长度",selection:$model.length) { ForEach(Array(5...10),id:\.self) { n in Text("\(n) 格").tag(n) } }.frame(width:126)
            Picker("策略",selection:$model.strategy) { ForEach(Strategy.allCases) { s in Text("\(s.code) · \(s.title)").tag(s).disabled(!model.available(s)) } }.frame(width:224)
        }.labelsHidden().disabled(model.busy || model.benchmarkRunning).onChange(of:model.strategy) { model.saveSettings() }.onChange(of:model.length) { if !model.available(model.strategy) { model.strategy = .expected } }
    }
}
