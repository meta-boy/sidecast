// Shows the sidecast page over the whole panel of a MacBook, the strip beside the notch included,
// which browsers leave black in full screen.
//   swiftc -O Sidecast.swift -o sidecast-view && ./sidecast-view '<the link of "sidecast url">'
// The link is remembered. Cmd-R reloads, Cmd-Tab goes to other apps, Cmd-Q quits.
import AppKit
import WebKit

final class PanelWindow: NSWindow {
    override var canBecomeKey: Bool { true }
    override var canBecomeMain: Bool { true }
    // AppKit would push the window below the menu bar
    override func constrainFrameRect(_ frameRect: NSRect, to screen: NSScreen?) -> NSRect { frameRect }
}

final class PanelWebView: WKWebView {
    override var safeAreaInsets: NSEdgeInsets { NSEdgeInsets(top: 0, left: 0, bottom: 0, right: 0) }
}

final class Delegate: NSObject, NSApplicationDelegate, WKNavigationDelegate {
    let link: URL
    var window: PanelWindow!
    var web: PanelWebView!
    var awake: NSObjectProtocol?

    init(link: URL) { self.link = link }

    func applicationDidFinishLaunching(_ note: Notification) {
        // the built-in panel is the one with a notch
        let screen = NSScreen.screens.first { $0.safeAreaInsets.top > 0 } ?? NSScreen.main ?? NSScreen.screens[0]
        window = PanelWindow(contentRect: screen.frame, styleMask: [.borderless], backing: .buffered, defer: false)
        window.backgroundColor = .black
        window.isReleasedWhenClosed = false
        let config = WKWebViewConfiguration()
        config.mediaTypesRequiringUserActionForPlayback = []
        web = PanelWebView(frame: NSRect(origin: .zero, size: screen.frame.size), configuration: config)
        web.autoresizingMask = [.width, .height]
        web.navigationDelegate = self
        window.contentView = web
        window.setFrame(screen.frame, display: true)

        let menu = NSMenu(), item = NSMenuItem(), sub = NSMenu()
        sub.addItem(withTitle: "Reload", action: #selector(reload), keyEquivalent: "r").target = self
        sub.addItem(withTitle: "Quit", action: #selector(NSApplication.terminate(_:)), keyEquivalent: "q")
        item.submenu = sub
        menu.addItem(item)
        NSApp.mainMenu = menu

        awake = ProcessInfo.processInfo.beginActivity(options: [.userInitiated, .idleDisplaySleepDisabled, .latencyCritical], reason: "showing a screen")
        window.makeKeyAndOrderFront(nil)
        NSApp.activate(ignoringOtherApps: true)
        web.load(URLRequest(url: link))
    }

    // above the menu bar only while in front, so that other apps stay usable
    func applicationDidBecomeActive(_ note: Notification) {
        NSApp.presentationOptions = [.hideDock, .hideMenuBar]
        window?.level = NSWindow.Level(rawValue: NSWindow.Level.mainMenu.rawValue + 1)
    }
    func applicationDidResignActive(_ note: Notification) {
        window?.level = .normal
    }
    func applicationShouldTerminateAfterLastWindowClosed(_ app: NSApplication) -> Bool { true }

    @objc func reload() { web.load(URLRequest(url: link)) }

    func webView(_ v: WKWebView, didFailProvisionalNavigation n: WKNavigation!, withError e: Error) {
        DispatchQueue.main.asyncAfter(deadline: .now() + 2) { self.reload() }
    }
    func webViewWebContentProcessDidTerminate(_ v: WKWebView) { reload() }
}

let store = UserDefaults(suiteName: "sidecast-view") ?? .standard
let given = CommandLine.arguments.dropFirst().first ?? store.string(forKey: "link") ?? ""
guard let link = URL(string: given), link.scheme == "https" || link.host == "localhost" else {
    FileHandle.standardError.write("usage: sidecast-view 'https://...#k=...'   (run \"sidecast url\" on the laptop)\n".data(using: .utf8)!)
    exit(2)
}
store.set(given, forKey: "link")
let app = NSApplication.shared
app.setActivationPolicy(.regular)
let delegate = Delegate(link: link)
app.delegate = delegate
app.run()
