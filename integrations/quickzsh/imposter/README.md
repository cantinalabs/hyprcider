# Imposter

A macOS port of [Impasto](https://github.com/andreumassanet/impasto) by [andreumassanet](https://github.com/andreumassanet), the Arch and Hyprland desktop with a dynamic island. It runs on [quickzsh](https://github.com/1knth/quickzsh) and comes with [Hyprcider](https://github.com/cantinalabs/hyprcider), which it uses for workspaces and windows.

This is not the original project and its author hasn't endorsed it. It was ported from commit `311b808` in December 2026. The layout, sizes, colours, palettes and behaviour are Impasto's, rewritten from QML to TSX and changed for macOS.

## Install

1. Install quickzsh 0.4.3 or newer and open it once.
2. In Hyprcider's settings, choose **Bars** and click **Connect**, then **Use the Imposter Theme**.

It is updated with Hyprcider. Your settings and your copy of `themes/imposter.tsx` stay as they are. **Disconnect** removes it, apart from your settings in `~/.config/quickzsh/imposter.json` and `~/Library/Application Support/imposter`.

## What it has

- **Island:** the clock, with music and a timer beside it. It opens to a glance on hover, the control centre on click, and shows volume changes and finished timers.
- **Bar:** sits on the macOS menu bar of every display, in the middle or on both sides of the notch. The app menus and status icons around it still work, and it takes no room from your windows. Two styles (grouped, one island) and seven workspace styles.
- **Panels:** control centre, launcher, workspace overview, session menu, appearance, tasks, keys, notifications, network, Bluetooth, volume, battery, system, weather, calendar, music and timer.
- **Desktop widgets:** clock, calendar, weather, music, system, battery, volume, timer, tasks and a GitHub grid.
- **Colours:** nine palettes, or adaptive colours from your wallpaper.

## Shortcuts

Every panel can be opened with `quickzsh ctl imposter <panel>`, so you can bind them in Hyprcider:

```ini
bind = ALT, Space, exec, quickzsh ctl imposter launcher
bind = ALT, C, exec, quickzsh ctl imposter centre
bind = ALT, O, exec, quickzsh ctl imposter overview
```

Or let quickzsh hold the shortcut in `imposter.json`: `"keys": { "launcher": "alt+space" }`.

There is also `timer 25 tea`, `timer stop`, `task Buy milk`, `palette nord` and `close`.

In the launcher, start with `=` for sums, `@` for windows, `!` for a timer and `>` for panels.

**Deleting text:** quickzsh has no name for the Delete key, so **←** or **Ctrl-H** removes a letter, **Ctrl-W** a word and **Ctrl-U** everything. Symbols that need Shift follow the US keyboard.

## Settings

The appearance panel covers the looks. Everything else is in `~/.config/quickzsh/imposter.json`, and changes apply when you save. Leave out what you don't want to change.

| Setting | Default | |
| --- | --- | --- |
| `palette` | `"adaptive"` | `catppuccin_mocha`, `catppuccin_latte`, `tokyo_night`, `gruvbox_dark`, `nord`, `rose_pine`, `cyberpunk`, `bauhaus`, `crimson` |
| `surface` | `"classic"` | `"glass"` blurs behind the widgets |
| `font` | `""` | The system font. Impasto uses Inter |
| `barStyle` | `"grouped"` | `island` puts everything in one capsule. Displays with a notch are always grouped |
| `islandAttached` | `false` | Joins the island to the top edge. With a notch it always is |
| `workspaceStyle` | `"dots"` | `bars`, `rings`, `numbers`, `roman`, `kanji`, `greek` |
| `workspaceCount` | `5` | Workspaces that always show |
| `chips` | `["attention", "network", "bluetooth", "volume", "battery"]` | Also `stats`, `weather`, `timer` |
| `clock24`, `clockSeconds`, `clockDate` | `true`, `false`, `false` | |
| `widgets` | `["clock", "calendar", "weather", "media", "stats"]` | Also `battery`, `volume`, `timer`, `tasks`, `github` |
| `weather`, `weatherPlace`, `fahrenheit` | `true`, `""`, `false` | |
| `githubUser` | `""` | Whose contributions the grid shows |
| `wallpapers` | `"~/Pictures"` | The folder in the appearance panel |
| `keys` | `{}` | A panel and its shortcut |

## Privacy and permissions

- **Weather** comes from wttr.in, as in Impasto. With no `weatherPlace`, it works out where you are from your IP address. `"weather": false` turns it off.
- **GitHub** is only asked when `githubUser` is set.
- macOS asks before quickzsh may control Music, Spotify, System Events (for dark mode) or loginwindow (to log out, restart or shut down). It may also ask about the folder your wallpaper is in.

## What is different from Impasto

**Changed for macOS**

- The bar shares the menu bar, so there are no spread or bezel styles. An app with very long menus, or a lot of status icons, can reach under it.
- With a notch, the island is the notch. It has no clock of its own until you point at it, and grows at the sides for music and timers.
- There is no dock, since macOS has one.
- Notifications: macOS doesn't share other apps' notifications, so the list shows windows that want attention and this shell's own notices.
- Power opens Battery settings, because changing the power mode needs an administrator. Airplane and Focus have no switch for apps, so Keep awake and Dark mode take their places.
- Music covers Music and Spotify, not every player.
- Brightness works on displays that macOS itself can dim.
- Newer versions of macOS hide the Wi-Fi name, so it says Connected.
- Icons are SF Symbols, and the overview shows app names instead of live window pictures.

**Not ported**

- The lock and login screens, terminal, GTK, Qt and app theming, package updates, and other parts of the Arch system
- The settings window, dragging things to rearrange them, and languages other than English
- The liquid glass style, and glass on the island and bar
- The analogue and sticker widget themes
- Sticky notes, the task board's columns, the pet, games, lyrics, the audio spectrum (the bars are animated but don't follow the sound), screen time, markets, servers, virtual machines, camera effects, screen capture and recording, clipboard history, emoji, and usage meters for coding tools

## Tests

Run `tests/imposter/test.sh` in Hyprcider's repository.

## Licence

GPL-3.0, the same as Impasto and unlike the rest of Hyprcider, which is MIT. See [LICENSE](LICENSE). Impasto is Copyright (C) andreumassanet.
