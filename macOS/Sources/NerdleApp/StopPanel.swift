import SwiftUI
import AppKit
import Carbon.HIToolbox

/// While the website demo runs, Chrome is in front and may even show its own stuck dialogs.
/// This always-on-top strip (above normal and modal windows, on every Space) plus a global
/// ⌥⌘. hot key make sure the demo can always be stopped without reaching the app window.
/// 演示结束后它留在屏幕上，一键关闭所有 Nerdle 网页（例如铺满屏幕的 12 个窗口）。
@MainActor final class StopPanel {
    static let shared = StopPanel()
    private var panel: NSPanel?
    private var hotKey: EventHotKeyRef?
    private var handler: EventHandlerRef?
    fileprivate weak var model: WebDemoModel?

    func show(_ model: WebDemoModel) {
        self.model = model
        if panel == nil {
            let p = NSPanel(contentRect:NSRect(x:0,y:0,width:440,height:52),styleMask:[.nonactivatingPanel,.borderless],backing:.buffered,defer:false)
            p.level = .statusBar
            p.collectionBehavior = [.canJoinAllSpaces,.fullScreenAuxiliary,.stationary]
            p.hidesOnDeactivate = false
            p.isFloatingPanel = true
            p.isOpaque = false
            p.backgroundColor = .clear
            p.hasShadow = true
            p.isMovableByWindowBackground = true
            p.contentView = NSHostingView(rootView:StopStrip().environmentObject(model))
            panel = p
        }
        if let screen = NSScreen.main {
            let f = screen.visibleFrame
            panel?.setFrameOrigin(NSPoint(x:f.midX-220,y:f.maxY-64))
        }
        panel?.orderFrontRegardless()
        registerHotKey()
    }
    func hide() {
        panel?.orderOut(nil)
        if let hotKey { UnregisterEventHotKey(hotKey);self.hotKey = nil }
    }
    private func registerHotKey() {
        guard hotKey == nil else { return }
        if handler == nil {
            var spec = EventTypeSpec(eventClass:OSType(kEventClassKeyboard),eventKind:UInt32(kEventHotKeyPressed))
            InstallEventHandler(GetApplicationEventTarget(),{ _,_,_ in
                DispatchQueue.main.async { MainActor.assumeIsolated { StopPanel.shared.model?.stop() } }
                return noErr
            },1,&spec,nil,&handler)
        }
        let id = EventHotKeyID(signature:OSType(0x4E52444C),id:1) // 'NRDL'
        RegisterEventHotKey(UInt32(kVK_ANSI_Period),UInt32(cmdKey|optionKey),id,GetApplicationEventTarget(),0,&hotKey)
    }
}

private struct StopStrip: View {
    @EnvironmentObject var web: WebDemoModel
    var body: some View {
        HStack(spacing:10) {
            if web.running { ProgressView().controlSize(.small) } else { Image(systemName:"checkmark.circle.fill").foregroundStyle(Palette.sage) }
            VStack(alignment:.leading,spacing:2) {
                Text(web.running ? "Nerdle 正在演示官网解题":"官网演示已结束").font(.system(size:12,weight:.semibold))
                Text(web.log.last?.text ?? "准备中…").font(.system(size:10)).lineLimit(1).foregroundStyle(Palette.secondary)
            }
            Spacer(minLength:4)
            if web.running {
                Button { web.stop() } label:{ Label("停止",systemImage:"stop.fill").font(.system(size:12,weight:.semibold)) }
                    .buttonStyle(.borderedProminent).tint(Palette.amber).help("也可以按 ⌥⌘.")
            }
            Button { web.closeAllPages() } label:{ Label("全部关闭",systemImage:"xmark.rectangle.fill").font(.system(size:12,weight:.semibold)) }
                .buttonStyle(.borderedProminent).tint(web.running ? Palette.secondary:Palette.sage).help("停止演示，并关闭 Chrome 里所有 Nerdle 网页")
            if !web.running {
                Button { web.dismissPanel() } label:{ Image(systemName:"xmark").font(.system(size:11,weight:.semibold)) }
                    .buttonStyle(.plain).foregroundStyle(Palette.secondary).help("收起悬浮条，网页保留")
            }
        }
        .padding(.horizontal,14).frame(width:440,height:52)
        .background(.regularMaterial,in:RoundedRectangle(cornerRadius:12))
        .overlay(RoundedRectangle(cornerRadius:12).stroke(Palette.border))
        .foregroundStyle(Palette.ink)
    }
}
