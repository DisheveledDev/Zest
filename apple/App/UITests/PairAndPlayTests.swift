import XCTest

/// Driven by scripts/e2e-ios.sh, which runs a real server and approves the device.
@MainActor final class PairAndPlayTests: XCTestCase {
    func testPairAndPlay() throws {
        let env = ProcessInfo.processInfo.environment
        guard let code = env["ZEST_CODE"], let email = env["ZEST_EMAIL"] else { throw XCTSkip("run scripts/e2e-ios.sh") }
        continueAfterFailure = false
        let app = XCUIApplication()
        app.launch()
        if app.buttons["Server options"].waitForExistence(timeout: 3) {  // still paired from an earlier run
            app.buttons["Server options"].firstMatch.tap()
            XCTAssert(app.buttons["Forget server"].firstMatch.waitForExistence(timeout: 5))
            app.buttons["Forget server"].firstMatch.tap()
            XCTAssert(app.staticTexts["Forget this server?"].waitForExistence(timeout: 5))
            let confirm = app.buttons["Forget server"].firstMatch
            XCTAssert(confirm.waitForExistence(timeout: 5))
            confirm.tap()
        }
        XCTAssert(app.textFields["email"].waitForExistence(timeout: 10))
        shot("1-setup")
        type(app.textFields["email"], email)
        type(app.textFields["code"], code + "\n")
        app.buttons["pair"].tap()
        XCTAssert(app.staticTexts["number"].waitForExistence(timeout: 20))
        shot("2-number")
        let item = app.buttons["item"].firstMatch
        XCTAssert(item.waitForExistence(timeout: 30))
        sleep(2)  // posters
        shot("3-library")
        app.buttons.matching(NSPredicate(format: "identifier == 'item' AND label CONTAINS 'Paper Lanterns'")).firstMatch.tap()
        XCTAssert(app.buttons["episode"].firstMatch.waitForExistence(timeout: 10))
        sleep(1)
        shot("4-series")
        app.navigationBars.buttons.element(boundBy: 0).tap()
        app.buttons["See all in My videos"].firstMatch.tap()
        sleep(1)
        shot("5-films")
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
        app.terminate()
        app.launch()  // secrets survive a restart
        XCTAssert(app.buttons["item"].firstMatch.waitForExistence(timeout: 20))
    }
    private func type(_ f: XCUIElement, _ s: String) { XCTAssert(f.waitForExistence(timeout: 10)); f.tap(); f.typeText(s) }
    private func shot(_ name: String) {
        let a = XCTAttachment(screenshot: XCUIScreen.main.screenshot())
        a.name = name; a.lifetime = .keepAlways
        add(a)
    }
}
