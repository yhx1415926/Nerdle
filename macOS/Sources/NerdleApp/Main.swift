import SwiftUI
import AppKit
import NerdleKit

@main struct NerdleDesktopApp: App {
    @StateObject private var model = AppModel()
    var body: some Scene {
        WindowGroup("Nerdle") {
            RootView().environmentObject(model).frame(minWidth:1220,minHeight:760).preferredColorScheme(.light)
                .task { NSApp.appearance = NSAppearance(named:.aqua);model.warm() }
        }.defaultSize(width:1340,height:900).windowResizability(.contentMinSize)
        .commands { CommandGroup(replacing:.newItem) { Button("随机一题") { model.start() }.keyboardShortcut("n");Button("每日一题") { model.start(daily:true) }.keyboardShortcut("d");Button("输入分享码…") { model.openEditor(.share) }.keyboardShortcut("o") } }
    }
}
struct RootView: View {
    @EnvironmentObject var model: AppModel
    var body: some View {
        HStack(spacing:0) {
            VStack(alignment:.leading,spacing:28) {
                HStack(spacing:10) {
                    ZStack { RoundedRectangle(cornerRadius:12).fill(Palette.sage);Image(systemName:"equal").font(.system(size:24,weight:.medium)).foregroundStyle(.white) }.frame(width:42,height:42)
                    VStack(alignment:.leading,spacing:3) { Text("NERDLE").font(.system(size:17,weight:.bold,design:.rounded)).tracking(2);Text("一个等式，六次机会").font(.system(size:10)).foregroundStyle(Palette.secondary) }
                }.padding(.top,15)
                VStack(spacing:7) {
                    ForEach(Destination.allCases) { destination in
                        Button { model.destination = destination;model.note = "";if destination != .solver { model.stopPlayback() } } label: {
                            HStack(spacing:12) { Image(systemName:destination.icon).font(.system(size:16)).frame(width:20);Text(destination.title).font(.system(size:14,weight:model.destination == destination ? .semibold:.regular));Spacer() }.padding(.horizontal,14).frame(height:44).foregroundStyle(model.destination == destination ? Palette.sage:Palette.secondary).background(model.destination == destination ? Color.white.opacity(0.9):.clear,in:RoundedRectangle(cornerRadius:11))
                        }.buttonStyle(.plain)
                    }
                }
                Spacer()
                VStack(alignment:.leading,spacing:8) { HStack(spacing:6) { Circle().fill(Palette.sage).frame(width:6,height:6);Text("本地运行").font(.system(size:11,weight:.medium)) };Text("题目与对局保存在这台 Mac\n日常玩法无需联网").font(.system(size:10)).lineSpacing(4).foregroundStyle(Palette.secondary) }
            }.padding(22).frame(width:218).background(Palette.sidebar)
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
                        case .learning: LearningView()
                        case .statistics: StatisticsView()
                        case .help: HelpView()
                        }
                    }.frame(maxWidth:1160).padding(32).frame(maxWidth:.infinity)
                }
                if model.busy || !model.note.isEmpty {
                    HStack(spacing:10) { if model.busy { ProgressView().controlSize(.small);Text("正在准备…") } else { Image(systemName:model.noteIsError ? "exclamationmark.circle":"checkmark.circle");Text(model.note) };Spacer();if !model.busy { Button { model.note = "" } label:{ Image(systemName:"xmark") }.buttonStyle(.plain) } }.font(.system(size:12)).foregroundStyle(model.noteIsError ? Palette.amber:Palette.sage).padding(.horizontal,32).frame(minHeight:43).background(.white).overlay(alignment:.top) { Rectangle().fill(Palette.border).frame(height:1) }
                }
            }.background(Palette.background)
        }.foregroundStyle(Palette.ink).sheet(item:$model.editor) { mode in PuzzleEditor(mode:mode).environmentObject(model) }
            .sheet(isPresented:$model.showDifficulty) { DifficultyPicker().environmentObject(model) }
    }
}
struct ModeControls: View {
    @EnvironmentObject var model: AppModel
    var extended = false
    var body: some View {
        HStack(spacing:12) {
            Picker("长度",selection:$model.length) { ForEach(extended ? Array(5...10):[8,10],id:\.self) { n in Text("\(n) 格").tag(n) } }.frame(width:126)
            Picker("策略",selection:$model.strategy) { ForEach(Strategy.allCases) { s in Text("\(s.code) · \(s.title)").tag(s).disabled(!model.available(s)) } }.frame(width:224)
        }.labelsHidden().disabled(model.busy || model.benchmarkRunning).onChange(of:model.strategy) { model.saveSettings() }.onChange(of:model.length) { if !model.available(model.strategy) { model.strategy = .expected } }
    }
}
