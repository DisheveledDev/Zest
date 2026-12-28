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
        shot("3-library")
        item.tap()
        sleep(6)
        shot("4-playing")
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
