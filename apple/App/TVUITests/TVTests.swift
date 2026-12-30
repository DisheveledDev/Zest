import XCTest

/// Driven by scripts/e2e-ios.sh with PLATFORM=tvOS, using only the remote.
@MainActor final class TVTests: XCTestCase {
    private let remote = XCUIRemote.shared
    func testPairAndPlay() throws {
        let env = ProcessInfo.processInfo.environment
        guard let code = env["ZEST_CODE"], let email = env["ZEST_EMAIL"] else { throw XCTSkip("run scripts/e2e-ios.sh") }
        continueAfterFailure = false
        let app = XCUIApplication()
        app.launch()
        XCTAssert(app.textFields["email"].waitForExistence(timeout: 15), "erase the app first")
        sleep(1)
        shot("1-setup")
        enter(app, app.textFields["email"], email)
        keys(app, code)  // “next” on the keyboard led here
        press(app, app.buttons["pair"])
        XCTAssert(app.buttons["same"].waitForExistence(timeout: 40), "a wrong email or code")
        shot("2-same")
        press(app, app.buttons["same"])
        if env["ZEST_PART"] == "store" { return store(app) }
        enterProfile(app)
        let series = app.buttons.matching(NSPredicate(format: "identifier == 'item' AND label CONTAINS 'Paper Lanterns'")).firstMatch
        XCTAssert(series.waitForExistence(timeout: 30))
        sleep(2)
        shot("4-library")
        if env["ZEST_PART"] == "layout" { return layout(app) }
        if env["ZEST_PART"] != "film" { episodes(app, series) }  // PART=film leaves this out
        film(app)
        tabs(app)
    }
    private func enterProfile(_ app: XCUIApplication) {
        let profile = app.buttons.matching(NSPredicate(format: "identifier == 'profile' AND label CONTAINS 'Everyone'")).firstMatch
        XCTAssert(profile.waitForExistence(timeout: 30))
        sleep(1)
        shot("3-profiles")
        press(app, profile)
        let pin = app.secureTextFields.firstMatch
        XCTAssert(pin.waitForExistence(timeout: 10))
        enter(app, pin, "2468")
        press(app, app.buttons["Continue"].firstMatch)
    }
    private func episodes(_ app: XCUIApplication, _ series: XCUIElement) {
        press(app, series)
        XCTAssert(app.buttons["episode"].firstMatch.waitForExistence(timeout: 10))
        XCTAssertEqual(app.buttons.matching(identifier: "season").count, 2)
        sleep(1)
        shot("5-series")
        // The first episode ends after 8 seconds, and the next one starts by itself.
        go(app, app.buttons["episode"].firstMatch)
        sleep(1)
        shot("5b-episode-lit")
        remote.press(.select)
        XCTAssert(app.buttons["play"].waitForExistence(timeout: 10))
        sleep(1)
        shot("6-episode")
        press(app, app.buttons["play"])
        let now = app.buttons["next-play"].firstMatch
        XCTAssert(now.waitForExistence(timeout: 40))
        sleep(1)
        shot("7-next")
        XCTAssert(now.hasFocus)
        remote.press(.select)
        XCTAssert(now.waitForNonExistence(timeout: 10))
        sleep(13)
        shot("8-second")
        back(app, until: app.buttons["play"])
        back(app, until: app.buttons["episode"].firstMatch)
        back(app, until: app.buttons["continue"].firstMatch)
        shot("9-continue")
        // From there to any other episode of the series
        press(app, app.buttons.matching(NSPredicate(format: "identifier == 'continue' AND label CONTAINS 'Paper Lanterns'")).firstMatch)
        XCTAssert(app.buttons["all-episodes"].waitForExistence(timeout: 10))
        sleep(1)
        shot("9b-from-continue")
        press(app, app.buttons["all-episodes"])
        let same = app.buttons.matching(NSPredicate(format: "identifier == 'episode' AND label CONTAINS 'The Crossing'")).firstMatch
        XCTAssert(same.waitForExistence(timeout: 10))
        sleep(2)
        shot("9c-all-episodes")
        XCTAssert(same.hasFocus)
        back(app, until: app.buttons["all-episodes"])
        back(app, until: app.buttons["continue"].firstMatch)
    }
    /// Pictures for the App Store, taken by scripts/store-shots.sh
    private func store(_ app: XCUIApplication) {
        let named = { (id: String, text: String) in app.buttons.matching(NSPredicate(format: "identifier == %@ AND label CONTAINS %@", id, text)).firstMatch }
        XCTAssert(app.buttons["continue"].firstMatch.waitForExistence(timeout: 30))
        sleep(5)
        remote.press(.down)
        sleep(2)
        shot("s1-library")
        press(app, named("continue", "The Keeper"))
        XCTAssert(app.buttons["subtitles"].waitForExistence(timeout: 10))
        sleep(3)
        shot("s2-film")
        press(app, app.buttons["subtitles"])
        sleep(1)
        remote.press(.down)
        sleep(1)
        remote.press(.select)
        sleep(2)
        press(app, app.buttons["play"])
        XCTAssert(app.staticTexts["subtitle"].waitForExistence(timeout: 30))
        sleep(13)  // until the controls fade
        shot("s5-playing")
        back(app, until: app.buttons["play"])
        back(app, until: app.buttons["continue"].firstMatch)
        press(app, named("continue", "Paper Lanterns"))
        press(app, app.buttons["all-episodes"])
        XCTAssert(app.buttons["episode"].firstMatch.waitForExistence(timeout: 10))
        sleep(3)
        shot("s3-season")
        back(app, until: app.buttons["all-episodes"])
        back(app, until: app.buttons["continue"].firstMatch)
        for _ in 0..<6 { remote.press(.up); usleep(300_000) }
        remote.press(.right)
        go(app, named("category", "Genres"))
        sleep(3)
        shot("s4-categories")
    }
    private func layout(_ app: XCUIApplication) {
        let genres = app.buttons.matching(NSPredicate(format: "identifier == 'category' AND label CONTAINS 'Genres'")).firstMatch
        for _ in 0..<4 { remote.press(.up); usleep(300_000) }
        remote.press(.right)
        XCTAssert(genres.waitForExistence(timeout: 10))
        sleep(1)
        shot("19-tab")
        for _ in 0..<2 { remote.press(.right); sleep(1) }
        for (row, choice) in [("sound", "French"), ("layout", "Categories")] {
            press(app, app.buttons[row].firstMatch.exists ? app.buttons[row].firstMatch : app.descendants(matching: .any)[row].firstMatch)
            sleep(2)
            shot("20-" + row)
            let c = app.descendants(matching: .any).matching(NSPredicate(format: "label == %@", choice)).firstMatch
            for _ in 0..<45 where !(c.exists && focused(app, choice)) { remote.press(.down); usleep(200_000) }
            remote.press(.select)
            sleep(2)
        }
        shot("21-settings")
        // It opens on the one chosen
        app.terminate()
        app.launch()
        enterProfile(app)
        XCTAssert(genres.waitForExistence(timeout: 10))
        sleep(2)
        shot("22-categories")
        press(app, genres)
        let drama = app.buttons.matching(NSPredicate(format: "identifier == 'category' AND label CONTAINS 'Drama'")).firstMatch
        XCTAssert(drama.waitForExistence(timeout: 10))
        sleep(1)
        shot("23-genres")
        press(app, drama)
        XCTAssert(app.buttons["item"].firstMatch.waitForExistence(timeout: 10))
        sleep(1)
        shot("24-drama")
        XCTAssertEqual(app.buttons.matching(identifier: "item").count, 2)
    }
    private func focused(_ app: XCUIApplication, _ label: String) -> Bool { app.descendants(matching: .any).matching(NSPredicate(format: "hasFocus == true AND label CONTAINS %@", label)).firstMatch.exists }
    /// Subtitles, and going on from where it stopped
    private func film(_ app: XCUIApplication) {
        let film = app.buttons.matching(NSPredicate(format: "identifier == 'item' AND label CONTAINS 'Copper Hill'")).firstMatch
        press(app, film)
        XCTAssert(app.buttons["subtitles"].waitForExistence(timeout: 10))
        press(app, app.buttons["subtitles"])
        sleep(1)
        shot("10-subtitles")
        remote.press(.down)
        sleep(1)
        remote.press(.select)
        sleep(2)
        shot("10b-chosen")
        sleep(1)
        press(app, app.buttons["play"])
        XCTAssert(app.staticTexts["subtitle"].waitForExistence(timeout: 20))
        sleep(13)
        shot("11-playing")
        back(app, until: app.buttons["play"])
        wait(for: [expectation(for: NSPredicate(format: "label BEGINSWITH 'Resume from'"), evaluatedWith: app.buttons["play"])], timeout: 10)
        shot("12-resume")
        back(app, until: app.buttons["continue"].firstMatch)
    }
    private func tabs(_ app: XCUIApplication) {
        for _ in 0..<4 { remote.press(.up); usleep(300_000) }
        for _ in 0..<2 { remote.press(.right); sleep(1) }  // past Categories
        sleep(1)
        remote.press(.down)
        sleep(1)
        shot("13a-search")
        app.typeText("crossing")
        XCTAssert(app.buttons["episode"].firstMatch.waitForExistence(timeout: 10))
        shot("13-search")
        for _ in 0..<4 { remote.press(.up); usleep(300_000) }
        remote.press(.right)
        XCTAssert(app.buttons["add"].firstMatch.waitForExistence(timeout: 10))
        sleep(1)
        shot("14-settings")
        for _ in 0..<7 { remote.press(.down); usleep(300_000) }
        shot("15-settings-below")
    }
    /// Moves to something with the remote, then presses it.
    private func press(_ app: XCUIApplication, _ e: XCUIElement) { go(app, e); remote.press(.select) }
    private func go(_ app: XCUIApplication, _ e: XCUIElement) {
        XCTAssert(e.waitForExistence(timeout: 10))
        for step in 0..<30 {
            if e.hasFocus { return }
            let f = app.descendants(matching: .any).matching(NSPredicate(format: "hasFocus == true")).firstMatch
            guard f.exists else { usleep(400_000); continue }
            if f.frame.width < 1200, f.frame.height < 700, f.frame.contains(CGPoint(x: e.frame.midX, y: e.frame.midY)) { return }  // a menu’s focus is on something inside it
            let (a, b) = (f.frame, e.frame), dx = b.midX - a.midX, dy = b.midY - a.midY
            let across = b.minY < a.maxY && b.maxY > a.minY
            if across != (step % 7 == 6) { remote.press(dx > 0 ? .right : .left) } else { remote.press(dy > 0 ? .down : .up) }
            usleep(300_000)
        }
        shot("lost")
        XCTFail("the remote cannot reach \(e)")
    }
    private func enter(_ app: XCUIApplication, _ e: XCUIElement, _ text: String) {
        press(app, e)
        sleep(2)  // the keyboard fills the screen
        keys(app, text)
    }
    /// Types, then goes down to “next” or “done”.
    private func keys(_ app: XCUIApplication, _ text: String) {
        app.typeText(text)
        for _ in 0..<5 { remote.press(.down); usleep(200_000) }
        shot("keyboard")
        remote.press(.select)
        sleep(2)
    }
    private func back(_ app: XCUIApplication, until e: XCUIElement) {
        for _ in 0..<3 { if e.exists, e.isHittable { return }; remote.press(.menu); if e.waitForExistence(timeout: 3) { sleep(1); return } }
        shot("lost")
        XCTFail("back does not lead to \(e)")
    }
    private func shot(_ name: String) {
        let a = XCTAttachment(screenshot: XCUIScreen.main.screenshot())
        a.name = name; a.lifetime = .keepAlways
        add(a)
    }
}
