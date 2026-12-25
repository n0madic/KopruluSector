# ADR 0032: Hotkey layouts

Status: accepted (2026-12-24), built. The user approved the design in the session of 2026-12-24, both stages at once: the
ready layouts and the player's own. It answers GitHub issue #14 (the view scrolled by W, A, S and D).

## Context

The original has one set of hotkeys and no way to change it. A command card's button names its string in
`stat_txt.tbl`; the string's first byte is its key, the marked letter in its words shows it, and each language's table
has its own letters (95 of deDE's and 78 of frFR's differ from enUS's). W, A, S and D cannot simply scroll the view: 54
commands have one of them, Attack, Stop and Build SCV among them.

StarCraft: Remastered has a hotkeys screen: a race, a unit, one of its commands, a new key. A key belongs to the command,
so a new key for Stop is every unit's. It has no ready layouts and no other keys for the view.

## Decision

1. **Four layouts.** The one chosen is the player's, on this computer, for every name in the login list.

   | Layout | A command's key | The view |
   |---|---|---|
   | Standard (the default) | the original's: its string's letter | the arrows, the numeric keypad |
   | Grid | its place on the card: QWE, ASD, ZXC | the same |
   | WASD | its place on the card: RTY, FGH, VBN | the same, and W, A, S, D |
   | Custom | the player's letter, else its string's | the same |

2. **A command is its string's number.** The simulation, the network and the replays know nothing of the layouts: they get
   the commands the card sent before. The game's file and the tables are not changed either; one function
   (`kp_ui_command_key`) gives a command's key, and the card's matching, its texts and the dialog all ask it.
3. **A place's key is the key's place on the keyboard,** a command's letter is the character typed. Under Grid and WASD the
   host tells which key a character came from (`KpUiKeys.typed_vk`, by the US layout's letter), so on a French keyboard the
   grid is AZE, QSD, WXC, and on a Russian one it works without a switch. The letters shown are what the keyboard prints
   there (`key_label`). A character that came from no key (a text event alone) is taken by itself, but a letter on a key in
   a sign's place is nobody's: Dvorak's `s` is on the semicolon, and the grid's S prints an `o` (`KP_UI_VK_NO_LETTER`).
   The view's W, A, S and D are places too.
   A browser tells what the keyboard prints only through `navigator.keyboard.getLayoutMap()` (Chromium, a secure page):
   it is asked at the start and each time the window gets the focus. Without it (Firefox, Safari) the letters shown are a
   QWERTY keyboard's and the dialog's message says so (`key_labels_us`); the keys themselves work by their place.
4. **Cancel stays on Escape in every layout,** and so does everything that is no letter. Only `a`..`z` can be given. The
   function keys, the control groups and the game's Ctrl and Alt combinations stay as they are, as in Remastered.
5. **W, A, S and D scroll only where they are no text and no combination:** not while an edit box has the focus, nor with
   Ctrl or Alt. They move the view as the arrows do, at the keys' scroll speed.
6. **The player's key goes before a string's.** Two commands of one card can have the same letter: the original has such
   pairs itself (Build SCV and Stop at the Command Center), and after a change of the language a string's new letter may
   be one the player gave to another command. The card looks for a command with a key of the player's first, then in the
   buttons' order as the original does.
7. **A letter given to a command leaves the others that had it beside it.** The commands on a card at the same time as the
   changed one lose the letter: they show `?`, the message names the first, Find goes to the next one, and OK waits until
   each has a letter again; with the last one given the focus goes from Find to OK, so Enter keeps the letters. The other
   layouts need none of the player's letters: with one of them chosen OK is there, and the letters wait as they are, the
   commands without one marked, until Custom is chosen again. Two states of one place (Siege Mode and Tank Mode) and a
   lifted building's buttons against a landed one's are never together, so they may share a letter. The original's own
   pairs are no conflict. A command given its string's letter again has no key of the player's.
8. **The texts.** A button whose key is its string's shows the original's bytes. Another shows the string's words without
   the mark, with the key after them: `Stop (T)`; the lines below the first (requirements, costs) stay.
9. **The dialog** (`koprulu\hotkeys.bin`, `kp_ui_hotkey_dialog.c`) opens from the game's options menu by Hotkeys, in
   Network's place outside a network game, below it in one. It is there only when the host has a keyboard: on a phone the
   menu is the original's until one is attached. It lists the race's units and buildings from the 1.17 tables (one of
   each name and card; a hero only for a command that no unit has), so it needs nothing of Remastered's. A unit's cards
   (its commands, a lifted building's, the build menus) turn by More. Nothing changes before OK. Defaults, which clears
   every letter of the player's, has no hotkey: a letter typed once too often must not press it.
10. **Storage.** The profile's section `KEYS`: the layout, then each command with a letter of the player's (u16 string,
    u8 letter, or 1 for a command left without a key, point 7). The schema's number does not change: a build before the section reads the profile without it. A section cut
    short or with an unknown layout is the Standard layout, an entry that names no command or letter is left out, and the
    rest of the profile stays. The player's letters are kept while another layout is chosen.
11. **The checks keep the original's keys** (`options originals`, the captures, the measurements), whatever the profile says.

## Consequences

- A letter kept from one language can hide another language's string letter on the same card: that command is then
  pressed by the mouse until it gets a letter in the dialog. The dialog does not point it out.
- Shift with a letter is the letter, as before, so Shift+T queues a Stop as Shift+S does in the Standard layout.
- Not done: keys other than letters, a key for the view other than the four, taking over the keys Remastered saved, and
  the dialog in the main menu (it draws the card's icons, which the game's console loads).

## Checks

`test_kp_ui` (`hotkeys_follow_the_layout`, `hotkey_texts_name_the_key`, `letters_scroll_the_map`,
`a_letter_leaves_its_command`, `hotkeys_dialog_changes_the_keys`, `hotkeys_dialog_gives_back_a_lost_key`,
`hotkeys_dialog_says_whose_letters`, `hotkeys_dialog_finds_every_command`: every command that any letter can leave without
a key is on a card of the dialog), `test_session.session_profile_keys`, `test_flow.hotkeys_are_the_profiles`,
`test_locale.the_hotkeys_texts_fit` (the messages and each command's name in each language), `tests/scripts/hotkeys.kps` in
the running game, on the web too (2026-12-25, a headless Chrome). By hand in a browser, 2026-12-25: the page given an
AZERTY keyboard's map showed A, Z, E on the grid's first row, and the page without a map its QWERTY message. No keyboard
but a US one was tried.
