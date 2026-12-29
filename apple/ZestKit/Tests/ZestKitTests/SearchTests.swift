import Testing
@testable import ZestKit

@Suite struct SearchTests {
    private func rank(_ text: String, _ query: String) -> Int? { SearchText(text).rank(SearchText(query)) }
    @Test func ignoresCaseAndTheAtTheStart() {
        #expect(rank("The Office", "OFFICE") == 0 && rank("The Office", "the office") == 0 && rank("Office Space", "The Office") == 1)
        #expect(rank("Into the Night", "night the") == 2 && rank("The The", "the") != nil && rank("The Matrix", "the") == nil && rank("Them!", "the") == 1)
    }
    @Test func ignoresAccentsAndPunctuation() {
        #expect(rank("Amélie", "amelie") == 0 && rank("Bob’s Burgers", "bobs bur") == 1 && rank("Spider-Man", "spiderman") == 3 && rank("Fast & Furious", "fast and furious") == 0 && rank("Ｈｅａｔ", "heat") == 0)
    }
    @Test func unfinishedWordsInAnyOrder() {
        #expect(rank("Firefly Shindig", "shin fire") == 2 && rank("Firefly", "fly fire") == nil && rank("Firefly", "  ") == nil && rank("Up", "p") == nil)
    }
}
