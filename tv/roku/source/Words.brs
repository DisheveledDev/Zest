' Everything Zest says, in one place, so that it can be translated.
function AllWords() as object
    return {
        pair_title: "Pair with your server"
        pair_help: "In your server’s web admin, open Devices and choose “Add a TV with a one-time code”. The code works once, within 10 minutes."
        pair_help2: "The server’s address is the one you type to open the web admin, such as 192.168.1.20."
        address: "Server address"
        code: "One-time code"
        code_help: "20 letters and digits. Spaces, hyphens and capitals don’t matter."
        address_help: "Such as 192.168.1.20"
        not_entered: "Not entered yet"
        pair: "Pair this TV"
        bad_code: "A one-time code has 20 letters and digits. Check it and try again."
        connecting: "Connecting"
        whos_watching: "Who’s watching?"
        pin_for: "PIN for {name}"
        try_again: "Try again"
        library: "Library"
        categories: "Categories"
        search: "Search"
        settings: "Settings"
        opening: "Opening the library"
        continue_watching: "Continue watching"
        empty_title: "No videos yet"
        empty: "Add a library in your server’s web admin. Videos appear here once the server has checked its folders."
        genre: "Genres"
        actor: "Actors"
        age: "Age ratings"
        best: "Highest rated"
        titles: "{n} titles"
        titles_one: "1 title"
        episodes: "{n} episodes"
        episodes_one: "1 episode"
        nothing_here: "Nothing here any more"
        search_for: "Search for a film, series or episode"
        found: "Results for “{text}”"
        nothing_found: "Nothing found for “{text}”"
        season: "Season {n}"
        specials: "Specials"
        not_numbered: "Not numbered"
        episode_n: "Episode {n}"
        episodes_n: "Episodes {n}"
        season_episode: "Season {s}, episode {e}"
        season_episodes: "Season {s}, episodes {e}"
        short_episode: "S{s} E{e}"
        min_left: "{n} min left"
        min_left_of: "{n} min left of {length}"
        hours_minutes: "{h} hr {m} min"
        hours: "{h} hr"
        minutes: "{m} min"
        watched: "Watched"
        rated: "Rated {n} out of 10"
        play: "Play"
        resume: "Resume from {time}"
        from_start: "Play from the start"
        all_episodes: "All episodes"
        mark_watched: "Mark as watched"
        mark_new: "Mark as not started"
        sound: "Sound"
        subtitles: "Subtitles"
        off: "Off"
        on: "On"
        as_it_comes: "As the video comes"
        unknown_language: "Unknown language"
        forced: "{name}, foreign dialogue only"
        sdh: "{name}, with sounds described"
        director: "Director: {name}"
        cast: "Cast: {names}"
        credit: "Details from {names}, reformatted by Zest."
        credit_ai: "AI helped to identify or summarise this, so check it if something looks wrong."
        loading: "Loading"
        finding_place: "Finding your place"
        preparing: "Getting this video ready. A large file can take a few minutes the first time."
        next_episode: "Next episode"
        starts_in: "Starts in {n} seconds"
        starts_in_one: "Starts in 1 second"
        play_now: "Play now"
        cancel: "Cancel"
        close: "Close"
        ok: "OK"
        no_subtitles: "Subtitles couldn’t be loaded, so this is playing without them."
        switch_profile: "Switch profile"
        switch_help: "You’re watching as {name}."
        open_first: "Open first"
        open_help: "Library shows rows of posters. Categories groups the same videos by genre, actor and rating. Both are always at the top of the screen."
        server_choice: "Server’s choice ({name})"
        sound_help: "The language to start with, when a video has it. It’s kept with your profile on your server."
        subtitles_help: "The language to start with, when a video has it. It’s kept with your profile on your server."
        size: "Subtitle size"
        size_help: "Only this TV uses this."
        small: "Small"
        medium: "Medium"
        large: "Large"
        largest: "Largest"
        play_next: "Play next episode"
        next_help: "When an episode ends, the next one starts after 10 seconds unless you cancel it."
        next_off: "This is off for {name} on the server. It can be turned on in the web admin, under Profiles."
        server: "Server"
        server_help: "The address this TV used last. It’s updated when your server moves."
        forget: "Forget this server"
        forget_help: "You’ll need a new one-time code to pair again. Your server keeps this TV on its list until you remove it there."
        forget_sure: "Forget this server?"
        version: "Version"
        about: "Zest is free and open source. Your languages and first tab are kept with your profile on your server. The other settings stay on this TV."
        problem_refused: "The server didn’t accept this TV. Try again in a moment. If it keeps happening, ask whoever runs the server whether this TV is still approved, or pair again."
        problem_code: "The server didn’t accept that code. Codes work once, for 10 minutes. Make a new one in the web admin and try again."
        problem_many: "Too many attempts. Wait ten minutes, then try again."
        problem_unreachable: "Zest couldn’t reach your server. Check that it’s running. Away from home, remote access has to be on in your server’s web admin."
        problem_pair_unreachable: "Nothing answered at that address. Check the address, and that this TV and your server are on the same network."
        problem_wrong_pin: "That PIN isn’t right."
        problem_too_many: "Too many wrong PINs. Wait five minutes, then try again."
        problem_not_found: "That video isn’t on the server any more, or this profile can’t see it."
        problem_unplayable: "This video can’t be played on a Roku. Your server may be able to convert it: see the library’s settings in the web admin."
        problem_player: "This TV can’t play this video."
        problem_other: "The server couldn’t do that. Try again."
    }
end function
function Txt(key as string, values = {} as object) as string
    if m.words = invalid then m.words = AllWords()
    text = m.words[key]
    if text = invalid then return key
    for each k in values
        v = values[k]
        if GetInterface(v, "ifString") = invalid then v = v.toStr()
        text = text.replace("{" + k + "}", v)
    end for
    return text
end function
' "1 episode" or "3 episodes"
function CountText(key as string, n as integer) as string
    if n = 1 then return Txt(key + "_one")
    return Txt(key, { n: n })
end function
function ProblemText(code as string) as string
    known = Txt("problem_" + code)
    if known = "problem_" + code then return Txt("problem_other")
    return known
end function
function Languages() as object
    return { ar: "Arabic", bg: "Bulgarian", cs: "Czech", da: "Danish", de: "German", el: "Greek", en: "English", es: "Spanish", et: "Estonian", fa: "Persian", fi: "Finnish", fr: "French", he: "Hebrew", hi: "Hindi", hr: "Croatian", hu: "Hungarian", id: "Indonesian", it: "Italian", ja: "Japanese", ko: "Korean", lt: "Lithuanian", lv: "Latvian", ms: "Malay", nl: "Dutch", no: "Norwegian", pl: "Polish", pt: "Portuguese", ro: "Romanian", ru: "Russian", sk: "Slovak", sl: "Slovenian", sr: "Serbian", sv: "Swedish", ta: "Tamil", te: "Telugu", th: "Thai", tr: "Turkish", uk: "Ukrainian", vi: "Vietnamese", zh: "Chinese" }
end function
function LanguageName(code as string) as string
    if code = "" or code = "und" then return Txt("unknown_language")
    name = Languages()[code]
    if name = invalid then return ucase(code)
    return name
end function
' "1 hr 42 min"
function LengthText(seconds as double) as string
    if seconds < 1 or seconds >= 604800 then return ""
    minutes = int((seconds + 30) / 60)
    if minutes < 1 then minutes = 1
    h = int(minutes / 60)
    if h = 0 then return Txt("minutes", { m: minutes })
    if minutes mod 60 = 0 then return Txt("hours", { h: h })
    return Txt("hours_minutes", { h: h, m: minutes mod 60 })
end function
' "1:02:09"
function ClockText(seconds as double) as string
    s = int(seconds)
    h = int(s / 3600)
    text = TwoDigits(int(s / 60) mod 60) + ":" + TwoDigits(s mod 60)
    if h > 0 then return h.toStr() + ":" + text
    if left(text, 1) = "0" then text = mid(text, 2)
    return text
end function
function TwoDigits(n as integer) as string
    if n < 10 then return "0" + n.toStr()
    return n.toStr()
end function
