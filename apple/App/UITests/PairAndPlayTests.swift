import XCTest

/// Driven by scripts/e2e-ios.sh, which runs a real server and approves the device.
@MainActor final class PairAndPlayTests: XCTestCase {
    func testPairAndPlay() throws {
        let env = ProcessInfo.processInfo.environment
        guard let code = env["ZEST_CODE"], let email = env["ZEST_EMAIL"] else { throw XCTSkip("run scripts/e2e-ios.sh") }
        continueAfterFailure = false
        let app = XCUIApplication()
        app.launch()
        if app.buttons["profile"].firstMatch.waitForExistence(timeout: 3) || app.buttons["Try again"].exists { app.terminate(); throw XCTSkip("still paired with another server: erase the app first") }
        for _ in 0..<3 where app.buttons["Options"].exists { settings(app); forget(app, at: 0); sleep(1) }  // still paired from an earlier run
        XCTAssert(app.textFields["email"].waitForExistence(timeout: 10))
        shot("1-setup")
        type(app.textFields["email"], email)
        type(app.secureTextFields["code"], code + "\n")
        app.buttons["pair"].tap()
        XCTAssert(app.staticTexts["number"].waitForExistence(timeout: 20) || app.buttons["same"].exists)  // a slow simulator may miss the first
        shot("2-number")
        XCTAssert(app.buttons["same"].waitForExistence(timeout: 30))  // approved, and now asks whether the numbers matched
        shot("2a-same")
        app.buttons["same"].tap()
        if env["ZEST_PART"] == "store" { return store(app) }
        XCTAssert(app.buttons["profile"].firstMatch.waitForExistence(timeout: 30))
        shot("2b-profiles")
        choose(app, "Everyone", pin: "1111")
        XCTAssert(app.staticTexts["That PIN isn’t right."].waitForExistence(timeout: 10))
        choose(app, "Everyone", pin: "2468")
        if env["ZEST_PART"] == "next" { return nextEpisode(app) }
        if env["ZEST_PART"] == "layout" { return try layout(app) }
        if env["ZEST_PART"] != "servers" { library(app); nextEpisode(app) }
        servers(app, env, email)
    }
    /// Pictures for the App Store, taken by scripts/store-shots.sh
    private func store(_ app: XCUIApplication) {
        let named = { (id: String, text: String) in app.buttons.matching(NSPredicate(format: "identifier == %@ AND label CONTAINS %@", id, text)).firstMatch }
        XCTAssert(app.buttons["continue"].firstMatch.waitForExistence(timeout: 30))
        sleep(4)
        shot("s1-library")
        let series = app.buttons.matching(NSPredicate(format: "identifier == 'item' AND label CONTAINS 'Paper Lanterns'")).firstMatch
        for _ in 0..<4 where !series.isHittable { app.swipeUp() }
        series.tap()
        if app.buttons["season"].firstMatch.waitForExistence(timeout: 5) { app.buttons["season"].firstMatch.tap() }
        XCTAssert(app.buttons["episode"].firstMatch.waitForExistence(timeout: 10))
        sleep(3)
        shot("s3-season")
        for _ in 0..<3 where !app.buttons["Options"].firstMatch.exists { app.navigationBars.buttons.element(boundBy: 0).tap(); sleep(1) }
        app.buttons["Categories"].firstMatch.tap()
        XCTAssert(named("category", "Genres").waitForExistence(timeout: 10))
        sleep(3)
        shot("s4-categories")
        app.buttons["Library"].firstMatch.tap()
        named("continue", "The Keeper").tap()
        XCTAssert(app.buttons["subtitles"].waitForExistence(timeout: 10))
        app.buttons["subtitles"].tap()
        app.buttons["English"].firstMatch.tap()
        sleep(3)
        shot("s2-film")
        XCUIDevice.shared.orientation = .landscapeLeft
        sleep(1)
        app.buttons["play"].tap()
        XCTAssert(app.staticTexts["subtitle"].waitForExistence(timeout: 30))
        sleep(5)  // until the controls fade
        shot("s5-playing")
        XCUIDevice.shared.orientation = .portrait
    }
    /// The two tabs, languages and which tab opens first, which the server keeps with the profile
    private func layout(_ app: XCUIApplication) throws {
        XCTAssert(app.buttons["item"].firstMatch.waitForExistence(timeout: 30))
        // Between the two at the top
        let genres = app.buttons.matching(NSPredicate(format: "identifier == 'category' AND label CONTAINS 'Genres'")).firstMatch
        sleep(1)
        shot("39-library")
        app.buttons["Categories"].firstMatch.tap()
        XCTAssert(genres.waitForExistence(timeout: 10))
        XCTAssertFalse(app.buttons["item"].firstMatch.exists)
        app.buttons["Library"].firstMatch.tap()
        XCTAssert(app.buttons["item"].firstMatch.waitForExistence(timeout: 5))
        XCTAssertFalse(genres.exists)
        settings(app)
        XCTAssert(app.buttons["layout"].waitForExistence(timeout: 10))
        shot("40-settings")
        for (row, choice) in [("sound", "French"), ("layout", "Categories")] {
            app.buttons[row].tap()
            sleep(1)
            // The tab behind the sheet has the same name, and cannot be tapped
            let named = app.descendants(matching: .any).matching(NSPredicate(format: "label == %@ AND (elementType == %d OR elementType == %d)", choice, XCUIElement.ElementType.button.rawValue, XCUIElement.ElementType.staticText.rawValue))
            let c = { named.allElementsBoundByIndex.last { $0.isHittable } }
            // A swipe would throw a short list on an iPad straight past it
            for _ in 0..<15 where c() == nil { app.coordinate(withNormalizedOffset: CGVector(dx: 0.5, dy: 0.62)).press(forDuration: 0.05, thenDragTo: app.coordinate(withNormalizedOffset: CGVector(dx: 0.5, dy: 0.45)), withVelocity: .slow, thenHoldForDuration: 0.2) }
            try XCTUnwrap(c()).tap()
            XCTAssert(app.buttons["layout"].waitForExistence(timeout: 5))
        }
        sleep(1)
        shot("41-chosen")
        app.buttons["Done"].firstMatch.tap()
        // It opens on the one chosen
        sleep(1)
        app.terminate()
        app.launch()
        choose(app, "Everyone", pin: "2468")
        XCTAssert(genres.waitForExistence(timeout: 10))
        sleep(2)
        shot("42-categories")
        genres.tap()
        let drama = app.buttons.matching(NSPredicate(format: "identifier == 'category' AND label CONTAINS 'Drama'")).firstMatch
        XCTAssert(drama.waitForExistence(timeout: 10))
        sleep(1)
        shot("43-genres")
        drama.tap()
        XCTAssert(app.buttons["item"].firstMatch.waitForExistence(timeout: 10))
        XCTAssertEqual(app.buttons.matching(identifier: "item").count, 2)
        sleep(1)
        shot("44-drama")
        app.buttons["item"].firstMatch.tap()
        XCTAssert(app.buttons["play"].waitForExistence(timeout: 10))
    }
    private func library(_ app: XCUIApplication) {
        let item = app.buttons["item"].firstMatch
        XCTAssert(item.waitForExistence(timeout: 30))
        sleep(2)  // posters
        shot("3-library")
        app.buttons.matching(NSPredicate(format: "identifier == 'item' AND label CONTAINS 'Paper Lanterns'")).firstMatch.tap()
        let seasons = app.buttons.matching(identifier: "season")
        XCTAssert(seasons.firstMatch.waitForExistence(timeout: 10))
        XCTAssertEqual(seasons.count, 2)  // season 2 is in another folder, spelled differently
        sleep(1)
        shot("4-series")
        seasons.firstMatch.tap()
        XCTAssert(app.buttons["episode"].firstMatch.waitForExistence(timeout: 10))
        XCTAssertEqual(app.buttons.matching(identifier: "episode").count, 2)
        sleep(1)
        shot("4b-season")
        app.navigationBars.buttons.element(boundBy: 0).tap()
        XCTAssert(seasons.firstMatch.waitForExistence(timeout: 10))
        app.navigationBars.buttons.element(boundBy: 0).tap()
        // Searching: any case, with or without “the”
        let search = app.searchFields.firstMatch
        if !search.waitForExistence(timeout: 3) { app.swipeDown() }
        type(search, "the LONG and")
        let found = app.buttons.matching(NSPredicate(format: "identifier == 'item' AND label CONTAINS 'Very Patient Film'")).firstMatch
        XCTAssert(found.waitForExistence(timeout: 5))
        XCTAssertEqual(app.buttons.matching(identifier: "item").count, 1)
        search.buttons.firstMatch.tap()  // clears it
        type(search, "crossing")
        XCTAssert(app.buttons["episode"].firstMatch.waitForExistence(timeout: 5))
        shot("4c-search")
        search.buttons.firstMatch.tap()
        for name in ["Cancel", "Close", "close"] where app.buttons[name].exists && app.buttons[name].isHittable { app.buttons[name].firstMatch.tap(); break }
        XCTAssert(app.buttons["See all in My videos"].firstMatch.waitForExistence(timeout: 5))
        app.buttons["See all in My videos"].firstMatch.tap()
        sleep(1)
        shot("5-films")
        // A film with its cover and subtitles stored inside it
        app.buttons.matching(NSPredicate(format: "identifier == 'item' AND label CONTAINS 'Copper Hill'")).firstMatch.tap()
        XCTAssert(app.buttons["subtitles"].waitForExistence(timeout: 10))
        app.buttons["subtitles"].tap()
        app.buttons["English"].firstMatch.tap()
        sleep(1)
        shot("14-inside")
        app.buttons["play"].tap()
        XCTAssert(app.staticTexts["subtitle"].waitForExistence(timeout: 15))
        XCTAssertEqual(app.staticTexts["subtitle"].label, "This line is stored inside the film.")
        sleep(4)  // until the controls fade
        shot("15-inside-playing")
        close(app)
        XCTAssert(app.buttons["play"].waitForExistence(timeout: 10))
        app.navigationBars.buttons.element(boundBy: 0).tap()
        app.buttons.matching(NSPredicate(format: "identifier == 'item' AND label CONTAINS 'Test Card'")).firstMatch.tap()
        XCTAssert(app.buttons["subtitles"].waitForExistence(timeout: 10))
        if !app.buttons["subtitles"].label.contains("English") {
            app.buttons["subtitles"].tap()
            app.buttons["English"].firstMatch.tap()
        }
        XCTAssert(app.staticTexts["A short summary from a file beside the film."].exists)
        shot("6-details")
        app.buttons["play"].tap()
        XCTAssert(app.staticTexts["subtitle"].waitForExistence(timeout: 15))
        XCTAssertEqual(app.staticTexts["subtitle"].label, "This line comes from a subtitle file.")
        shot("7-playing")
        sleep(12)  // long enough to be remembered
        close(app)
        let resume = app.buttons.matching(NSPredicate(format: "identifier == 'play' AND label BEGINSWITH 'Resume from'")).firstMatch
        XCTAssert(resume.waitForExistence(timeout: 10))
        app.terminate()
        app.launch()  // secrets survive a restart, but the PIN has to be entered again
        choose(app, "Everyone", pin: "2468")
        let going = app.buttons["continue"].firstMatch
        XCTAssert(going.waitForExistence(timeout: 20))
        XCTAssert(going.label.contains("Test Card"))
        sleep(1)
        shot("8-continue")
        going.tap()
        XCTAssert(app.buttons["play"].waitForExistence(timeout: 10))
        XCTAssert(app.buttons["play"].label.hasPrefix("Resume from"), app.buttons["play"].label)
        sleep(1)
        shot("9-resume")
        // It really starts there, and closing it at once does not lose the place.
        app.buttons["play"].tap()
        XCTAssert(app.staticTexts["subtitle"].waitForExistence(timeout: 15))
        XCTAssertEqual(app.staticTexts["subtitle"].label, "This line comes ten seconds in.")
        shot("9b-resumed")
        close(app)
        XCTAssert(app.buttons["play"].waitForExistence(timeout: 10))
        wait(for: [expectation(for: NSPredicate(format: "label BEGINSWITH 'Resume from'"), evaluatedWith: app.buttons["play"])], timeout: 10)
        app.buttons["Play from the start"].firstMatch.tap()
        XCTAssert(app.staticTexts["subtitle"].waitForExistence(timeout: 15))
        XCTAssertEqual(app.staticTexts["subtitle"].label, "This line comes from a subtitle file.")
        close(app)
        XCTAssert(app.buttons["play"].waitForExistence(timeout: 10))
        app.navigationBars.buttons.element(boundBy: 0).tap()
        // Two videos in the film library that are not films
        let row = app.buttons["identify"].firstMatch
        XCTAssert(row.waitForExistence(timeout: 10))
        XCTAssert(row.label.contains("2"), row.label)
        row.tap()
        let unsure = app.buttons.matching(identifier: "unidentified")
        XCTAssert(unsure.firstMatch.waitForExistence(timeout: 10))
        sleep(1)
        shot("11-unsure")
        unsure.firstMatch.tap()
        XCTAssert(app.buttons["choice"].firstMatch.waitForExistence(timeout: 10))
        XCTAssert(app.staticTexts["file"].label.contains("The Lighthouse"))
        XCTAssert(app.buttons["Series"].isSelected)
        XCTAssertFalse(app.buttons["save"].isEnabled)
        app.buttons["choice"].firstMatch.tap()
        let pictures = app.buttons.matching(identifier: "picture")
        XCTAssert(pictures.element(boundBy: 2).waitForExistence(timeout: 15))
        pictures.element(boundBy: 1).tap()
        XCTAssert(pictures.element(boundBy: 1).isSelected)
        sleep(2)
        shot("12-identify")
        app.swipeUp()
        sleep(1)
        shot("12b-identify")
        app.buttons["save"].tap()
        XCTAssert(unsure.firstMatch.waitForExistence(timeout: 10))
        let one = expectation(for: NSPredicate(format: "count == 1"), evaluatedWith: unsure)
        wait(for: [one], timeout: 10)
        unsure.firstMatch.tap()
        XCTAssert(app.buttons["Personal video"].waitForExistence(timeout: 10))
        app.buttons["Personal video"].tap()
        let save = app.buttons["save"]
        wait(for: [expectation(for: NSPredicate(format: "isEnabled == true"), evaluatedWith: save)], timeout: 10)
        sleep(1)
        shot("13-personal")
        save.tap()
        XCTAssert(app.staticTexts["Nothing left to identify"].waitForExistence(timeout: 10))
        app.navigationBars.buttons.element(boundBy: 0).tap()
        XCTAssert(app.buttons["item"].firstMatch.waitForExistence(timeout: 10))
        XCTAssertFalse(app.buttons["identify"].exists)
        // Changing details by hand
        app.buttons["See all in My videos"].firstMatch.tap()
        app.buttons.matching(NSPredicate(format: "identifier == 'item' AND label CONTAINS 'Low Tide'")).firstMatch.tap()
        XCTAssert(app.buttons["play"].waitForExistence(timeout: 10))
        app.buttons["Video options"].firstMatch.tap()
        app.buttons["Edit details"].firstMatch.tap()
        let genre = app.buttons.matching(NSPredicate(format: "identifier == 'genre' AND label CONTAINS 'Comedy'")).firstMatch
        XCTAssert(app.staticTexts["In use now. If it’s missing or not good enough, choose another below."].waitForExistence(timeout: 15))
        XCTAssertFalse(app.sliders.firstMatch.exists)  // the score is not something to edit
        sleep(2)
        shot("16-edit")
        // A poster from this device
        let photos = app.buttons["photos"]
        for _ in 0..<6 where !(photos.exists && photos.isHittable) { app.swipeUp(velocity: .slow) }
        shot("16b-own")
        photos.tap()
        let photo = app.images.matching(NSPredicate(format: "label BEGINSWITH 'Photo,'")).firstMatch
        if !photo.waitForExistence(timeout: 20) { print(app.debugDescription) }
        photo.tap()
        XCTAssert(app.images["own"].waitForExistence(timeout: 15))
        sleep(1)
        shot("16c-own-chosen")
        for _ in 0..<6 where !(genre.exists && genre.isHittable) { app.swipeUp(velocity: .slow) }
        genre.tap()
        XCTAssert(genre.isSelected)
        shot("17-edit-details")
        let done = app.buttons["save"]
        app.swipeUp()
        sleep(1)
        shot("18-edit-sharing")
        done.tap()
        XCTAssert(app.staticTexts.matching(NSPredicate(format: "label CONTAINS 'Comedy'")).firstMatch.waitForExistence(timeout: 10))
        shot("19-edited")
        app.navigationBars.buttons.element(boundBy: 0).tap()
        app.navigationBars.buttons.element(boundBy: 0).tap()
        XCTAssert(app.buttons["Options"].firstMatch.waitForExistence(timeout: 10))
        app.buttons["Options"].firstMatch.tap()
        app.buttons["Switch profile"].firstMatch.tap()
        choose(app, "Kids", pin: nil)
        XCTAssert(app.buttons["item"].firstMatch.waitForExistence(timeout: 20))
        sleep(1)
        shot("10-kids")
        XCTAssertFalse(app.buttons["continue"].exists)
        XCTAssertFalse(app.buttons["identify"].exists)
        XCTAssertFalse(app.buttons.matching(NSPredicate(format: "identifier == 'item' AND label CONTAINS 'VID_2041'")).firstMatch.exists)  // calling it personal does not get it past the age limit
        XCTAssert(app.buttons.matching(NSPredicate(format: "identifier == 'item' AND label CONTAINS 'Test Card'")).firstMatch.exists)   // rated PG
        XCTAssertFalse(app.buttons.matching(NSPredicate(format: "identifier == 'item' AND label CONTAINS 'Copper Hill'")).firstMatch.exists)  // not rated
    }
    /// An episode that ends goes on to the next one, unless this device or the profile is set not to.
    private func nextEpisode(_ app: XCUIApplication) {
        if app.buttons["Options"].firstMatch.waitForExistence(timeout: 20), !app.buttons["identify"].exists, app.buttons.matching(NSPredicate(format: "label CONTAINS 'Paper Lanterns'")).count == 0 {  // still the child
            settings(app)
            XCTAssertFalse(nextSwitch(app).isEnabled)  // the profile decides
            sleep(1)
            shot("30-profile-off")
            app.buttons["Done"].tap()
            app.buttons["Options"].firstMatch.tap()
            app.buttons["Switch profile"].firstMatch.tap()
            choose(app, "Everyone", pin: "2468")
        }
        settings(app)
        app.buttons.matching(NSPredicate(format: "label BEGINSWITH 'Subtitles'")).firstMatch.tap()
        app.buttons["English"].firstMatch.tap()
        sleep(1)
        if app.navigationBars["Subtitles"].exists { app.navigationBars["Subtitles"].buttons.element(boundBy: 0).tap() }  // choosing the same one again leaves the list open
        XCTAssert(app.buttons["Done"].waitForExistence(timeout: 5) && nextSwitch(app).exists)
        turn(app, on: true)  // an earlier run may have left it off
        sleep(1)
        shot("31-next-setting")
        app.buttons["Done"].tap()
        app.buttons.matching(NSPredicate(format: "identifier == 'item' AND label CONTAINS 'Paper Lanterns' AND label CONTAINS '3 episodes'")).firstMatch.tap()
        app.buttons["season"].firstMatch.tap()
        XCTAssert(app.buttons.matching(NSPredicate(format: "identifier == 'episode' AND label CONTAINS 'Episode 1' AND label CONTAINS 'First Light' AND label CONTAINS 'lantern shop' AND label CONTAINS 'min'")).firstMatch.waitForExistence(timeout: 10))
        sleep(3)
        shot("31b-cards")
        app.buttons["episode"].firstMatch.tap()
        let now = app.buttons["next-play"].firstMatch, cancel = app.buttons["next-cancel"].firstMatch
        XCTAssert(app.buttons["play"].waitForExistence(timeout: 10))
        app.buttons["play"].tap()
        XCTAssert(cancel.waitForExistence(timeout: 30))
        shot("32-next")
        cancel.tap()
        XCTAssert(app.staticTexts["Watched"].waitForExistence(timeout: 10))
        app.buttons["play"].tap()
        XCTAssert(now.waitForExistence(timeout: 30))
        XCTAssert(app.staticTexts["subtitle"].waitForExistence(timeout: 30))  // by itself, with the subtitles of the last one
        XCTAssertEqual(app.staticTexts["subtitle"].label, "This line belongs to the second episode.")
        XCTAssertFalse(now.exists)
        shot("33-second")
        sleep(11)  // less than ten seconds would not count as started
        close(app)
        XCTAssert(app.buttons["play"].waitForExistence(timeout: 10))
        for _ in 0..<3 { app.navigationBars.buttons.element(boundBy: 0).tap(); sleep(1) }
        settings(app)
        turn(app, on: false)
        app.buttons["Done"].tap()
        app.buttons.matching(NSPredicate(format: "identifier == 'item' AND label CONTAINS 'Paper Lanterns' AND label CONTAINS '3 episodes'")).firstMatch.tap()
        app.buttons["season"].firstMatch.tap()
        XCTAssert(app.buttons.matching(NSPredicate(format: "identifier == 'episode' AND label CONTAINS 'left of'")).firstMatch.waitForExistence(timeout: 10))
        sleep(2)
        shot("33b-cards")
        app.buttons["episode"].firstMatch.tap()
        XCTAssert(app.buttons["play"].waitForExistence(timeout: 10))
        app.buttons["play"].tap()
        XCTAssertFalse(now.waitForExistence(timeout: 16))
        close(app)
        XCTAssert(app.buttons["play"].waitForExistence(timeout: 10))
        for _ in 0..<3 { app.navigationBars.buttons.element(boundBy: 0).tap(); sleep(1) }
        settings(app)
        turn(app, on: true)
        app.buttons["Done"].tap()
        // From “Continue watching” to any other episode of the series
        app.buttons.matching(NSPredicate(format: "identifier == 'continue' AND label CONTAINS 'Paper Lanterns'")).firstMatch.tap()
        XCTAssert(app.buttons["all-episodes"].waitForExistence(timeout: 10))
        shot("34-from-continue")
        app.buttons["all-episodes"].tap()
        XCTAssert(app.buttons.matching(NSPredicate(format: "identifier == 'episode' AND label CONTAINS 'The Crossing'")).firstMatch.waitForExistence(timeout: 10))
        app.buttons["seasons"].tap()
        app.buttons["Season 2"].firstMatch.tap()
        let other = app.buttons.matching(NSPredicate(format: "identifier == 'episode' AND label CONTAINS 'Home Again'")).firstMatch
        XCTAssert(other.waitForExistence(timeout: 10))
        sleep(2)
        shot("35-season-2")
        other.tap()
        XCTAssert(app.buttons["play"].waitForExistence(timeout: 10))
        XCTAssert(app.staticTexts["Home Again"].exists)
        XCTAssertFalse(app.buttons["all-episodes"].exists)  // going back is enough
        for _ in 0..<3 { app.navigationBars.buttons.element(boundBy: 0).tap(); sleep(1) }
    }
    private func nextSwitch(_ app: XCUIApplication) -> XCUIElement {  // the iPad's settings window is shorter than a phone
        let s = app.switches["next"].firstMatch
        _ = s.waitForExistence(timeout: 2)
        for _ in 0..<4 where !(s.exists && s.isHittable) { app.swipeUp(velocity: .slow) }
        return s
    }
    private func turn(_ app: XCUIApplication, on: Bool) {
        let s = nextSwitch(app), want = on ? "1" : "0"
        if s.value as? String != want { app.switches["next"].switches.firstMatch.tap() }
        XCTAssertEqual(s.value as? String, want)
    }
    /// Settings, and a second server
    private func servers(_ app: XCUIApplication, _ env: [String: String], _ email: String) {
        guard let second = env["ZEST_SECOND"], let code2 = env["ZEST_CODE2"] else { return XCTFail("no second server") }
        XCTAssert(app.buttons["Options"].firstMatch.waitForExistence(timeout: 20))
        settings(app)
        sleep(1)
        shot("20-settings")
        XCTAssertEqual(app.buttons.matching(identifier: "server").count, 1)
        app.buttons["add"].tap()
        type(app.textFields["email"], email)
        app.buttons["manual"].tap()
        type(app.textFields["address"], second)
        type(app.secureTextFields["code"], code2 + "\n")
        shot("21-add")
        app.buttons["pair"].tap()
        XCTAssert(app.buttons["same"].waitForExistence(timeout: 40))
        app.buttons["same"].tap()
        XCTAssert(app.buttons.matching(NSPredicate(format: "identifier == 'item' AND label CONTAINS 'Another House'")).firstMatch.waitForExistence(timeout: 20))
        XCTAssertFalse(app.buttons.matching(NSPredicate(format: "label CONTAINS 'Test Card'")).firstMatch.exists)
        settings(app)
        XCTAssertEqual(app.buttons.matching(identifier: "server").count, 2)
        app.buttons["Change My server 2"].tap()
        let name = app.textFields["name"]
        XCTAssert(name.waitForExistence(timeout: 5))
        name.tap()
        name.typeText(String(repeating: XCUIKeyboardKey.delete.rawValue, count: 20) + "Cabin\n")
        shot("21b-rename")
        app.navigationBars["Cabin"].buttons.element(boundBy: 0).tap()  // the library's own bar is still behind this one
        XCTAssert(app.buttons["Cabin"].firstMatch.waitForExistence(timeout: 5))
        sleep(1)
        shot("22-two-servers")
        app.buttons.matching(NSPredicate(format: "identifier == 'server' AND label == 'My server'")).firstMatch.tap()
        choose(app, "Everyone", pin: "2468")
        XCTAssert(app.buttons.matching(NSPredicate(format: "identifier == 'item' AND label CONTAINS 'Test Card'")).firstMatch.waitForExistence(timeout: 20))
        app.terminate()
        app.launch()  // opens the one used last
        choose(app, "Everyone", pin: "2468")
        XCTAssert(app.buttons["Options"].firstMatch.waitForExistence(timeout: 20))
        settings(app)
        forget(app, "Cabin")
        XCTAssert(app.buttons["add"].waitForExistence(timeout: 5))
        XCTAssertEqual(app.buttons.matching(identifier: "server").count, 1)
    }
    private func settings(_ app: XCUIApplication) {
        app.buttons["Options"].firstMatch.tap()
        XCTAssert(app.buttons["Settings"].firstMatch.waitForExistence(timeout: 5))
        app.buttons["Settings"].firstMatch.tap()
        XCTAssert(app.buttons["server"].firstMatch.waitForExistence(timeout: 5))
    }
    private func forget(_ app: XCUIApplication, _ name: String? = nil, at n: Int = 0) {
        if let name { app.buttons["Change \(name)"].tap() } else { app.buttons.matching(identifier: "change").element(boundBy: n).tap() }
        XCTAssert(app.textFields["name"].waitForExistence(timeout: 5))
        app.buttons["Forget server"].firstMatch.tap()
        sleep(1)
        let all = app.buttons.matching(NSPredicate(format: "label == 'Forget server'"))
        all.element(boundBy: all.count - 1).tap()  // the question's own button
    }
    private func choose(_ app: XCUIApplication, _ name: String, pin: String?) {
        let p = app.buttons.matching(NSPredicate(format: "identifier == 'profile' AND label CONTAINS %@", name)).firstMatch
        XCTAssert(p.waitForExistence(timeout: 20))
        p.tap()
        guard let pin else { return }
        let f = app.secureTextFields["PIN"].firstMatch
        XCTAssert(f.waitForExistence(timeout: 10))
        f.typeText(pin)
        app.alerts.buttons["Continue"].firstMatch.tap()
    }
    private func close(_ app: XCUIApplication) {
        let b = app.buttons["Close"].firstMatch
        for _ in 0..<3 where !b.isHittable { app.coordinate(withNormalizedOffset: CGVector(dx: 0.5, dy: 0.5)).tap(); sleep(1) }  // shows the controls
        b.tap()
    }
    private func type(_ f: XCUIElement, _ s: String) { XCTAssert(f.waitForExistence(timeout: 10)); f.tap(); f.typeText(s) }
    private func shot(_ name: String) {
        let a = XCTAttachment(screenshot: XCUIScreen.main.screenshot())
        a.name = name; a.lifetime = .keepAlways
        add(a)
    }
}
