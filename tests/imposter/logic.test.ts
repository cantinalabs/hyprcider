// QUICKZSH_RUNTIME=/Applications/QuickZsh.app/Contents/Resources/runtime ./test.sh
import { expect, test } from "bun:test";
import { calculate, clockText, countdown, match, monthGrid, parseTimer, stageOf, stages, workspaceSign } from "../../integrations/quickzsh/imposter/logic";
import { clean, DEFAULTS } from "../../integrations/quickzsh/imposter/settings";
import { parseBluetooth, parseGithub, parseTrack, parseWeather } from "../../integrations/quickzsh/imposter/system";
import { bmpPixels, paletteFrom, pickAccent, swatches } from "../../integrations/quickzsh/imposter/theme";

test("sums", () => {
  expect(calculate("2+3*4")).toBe(14);
  expect(calculate("(2+3)*4")).toBe(20);
  expect(calculate("-2^2")).toBe(-4);
  expect(calculate("2^-1")).toBe(0.5);
  expect(calculate("0.1+0.2")).toBe(0.3);
  expect(calculate("2^3^2")).toBe(512);
  expect(calculate("10 % 4")).toBe(2);
  for (const text of ["", "safari", "1/0", "2+", "(1", "1)", "1.2.3", "2 process.exit()", "7zip"]) expect(calculate(text)).toBeNull();
});

test("timers", () => {
  expect(parseTimer("5:30")).toEqual({ ms: 330_000, label: "" });
  expect(parseTimer("1:02:03 long walk")).toEqual({ ms: 3_723_000, label: "long walk" });
  expect(parseTimer("25 tea")).toEqual({ ms: 1_500_000, label: "tea" });
  expect(parseTimer("1h30")).toEqual({ ms: 5_400_000, label: "" });
  expect(parseTimer("2m30")).toEqual({ ms: 150_000, label: "" });
  expect(parseTimer("90s")).toEqual({ ms: 90_000, label: "" });
  for (const text of ["", "0", "tea", "12*9", "0:00"]) expect(parseTimer(text)).toBeNull();
  expect(countdown(330_000)).toBe("05:30");
  expect(countdown(3_723_000)).toBe("1:02:03");
});

test("search ranks the closest names first", () => {
  expect(match("Safari", "saf")).toBeGreaterThan(match("Visual Safari", "saf"));
  expect(match("Visual Studio Code", "code")).toBeGreaterThan(match("Xcode", "code"));
  expect(match("Finder", "fdr")).toBeGreaterThan(0);
  expect(match("Finder", "xyz")).toBe(-1);
});

test("months start on monday", () => {
  const february = monthGrid(2027, 1);
  expect(february.length).toBe(4);
  expect(february[0]![0]!.date.getDate()).toBe(1);
  const august = monthGrid(2026, 7);
  expect(august.length).toBe(6);
  expect(august[0]!.filter((day) => day.inside).length).toBe(2);
});

test("clock and workspace names", () => {
  expect(clockText(new Date(2026, 0, 1, 17, 4), true)).toBe("17:04");
  expect(clockText(new Date(2026, 0, 1, 17, 4), false)).toBe("05:04 PM");
  expect(clockText(new Date(2026, 0, 1, 0, 4), true)).toBe("00:04");
  expect(workspaceSign("roman", 4, "4")).toBe("IV");
  expect(workspaceSign("kanji", 12, "12")).toBe("12");
});

test("settings with wrong values keep the defaults", () => {
  expect(clean(null)).toEqual(DEFAULTS);
  expect(clean([1])).toEqual(DEFAULTS);
  const read = clean({ barStyle: "bezel", weather: "no", dock: true, workspaceCount: 99, widgets: ["clock", "toaster"], keys: { launcher: "alt+space", centre: 4 }, palette: "nord" });
  expect(read).toEqual({ ...DEFAULTS, workspaceCount: 10, widgets: ["clock"], keys: { launcher: "alt+space" }, palette: "nord" });
});

test("music answers", () => {
  const line = (...parts: string[]) => parts.join("\u001f");
  expect(parseTrack("Spotify", line("playing", "x", "Song", "Band", "Album", "200000", "12,5", "https://a/b"))).toMatchObject({ playing: true, title: "Song", duration: 200, position: 12.5, cover: "https://a/b" });
  expect(parseTrack("Music", line("paused", "x", "Song", "Band", "Album", "200.5", "3"))).toMatchObject({ playing: false, duration: 200.5, cover: "" });
  expect(parseTrack("Music", line("stopped", "", "", "", "", "", ""))).toBeNull();
  expect(parseTrack("Music", "")).toBeNull();
});

const block = (time: number, code = "113") => ({ time: String(time * 100), tempC: String(time), tempF: "50", weatherCode: code, chanceofrain: "10" });
const report = {
  current_condition: [{ temp_C: "9", temp_F: "48", FeelsLikeC: "7", FeelsLikeF: "45", weatherCode: "113", weatherDesc: [{ value: "Sunny " }], humidity: "40", windspeedKmph: "10", windspeedMiles: "6", localObsDateTime: "2026-12-24 08:30 PM" }],
  nearest_area: [{ areaName: [{ value: "Kyoto" }] }],
  weather: [0, 1].map(() => ({ mintempC: "2", maxtempC: "11", mintempF: "36", maxtempF: "52", astronomy: [{ sunrise: "07:05 AM", sunset: "04:50 PM" }], hourly: [0, 3, 6, 9, 12, 15, 18, 21].map((time) => block(time)) })),
};
test("weather at night and the next six steps", () => {
  const now = parseWeather(report, false)!;
  expect(now).toMatchObject({ place: "Kyoto", temperature: 9, description: "Sunny", symbol: "moon.stars.fill", low: 2, high: 11, wind: "10 km/h" });
  expect(now.hours.map((entry) => entry.hour)).toEqual([21, 0, 3, 6, 9, 12]);
  expect(parseWeather(report, true)!.temperature).toBe(48);
  expect(parseWeather({}, false)).toBeNull();
});

test("bluetooth and github", () => {
  expect(parseBluetooth(JSON.stringify({ SPBluetoothDataType: [{ controller_properties: { controller_state: "attrib_on" }, device_connected: [{ Buds: { device_batteryLevelLeft: "80%" } }, { Keyboard: {} }] }] }))).toEqual({ on: true, devices: [{ name: "Buds", battery: "80%" }, { name: "Keyboard", battery: "" }] });
  expect(parseGithub('<td data-date="2026-01-02" data-level="3" class="x"></td><td tabindex="0" data-level="1" data-date="2026-01-01"></td>')).toEqual([1, 3]);
});

test("the accent is the saturated middle tone of the picture", () => {
  const pixels = [...Array(50).fill([10, 10, 12]), ...Array(20).fill([220, 90, 40]), ...Array(30).fill([240, 240, 240])] as [number, number, number][];
  const accent = pickAccent(swatches(pixels));
  expect(accent.map(Math.round)).toEqual([220, 90, 40]);
  expect(paletteFrom(accent)).toMatchObject({ accent: "#dc5a28", accentText: "#11111b" });
  expect(pickAccent(swatches([]))).toEqual([10, 132, 255]);
  expect(bmpPixels(new Uint8Array(10))).toEqual([]);
});

test("the bar fits the menu bar and the notch of every display", () => {
  const display = { id: 1, x: 0, y: 0, width: 5120, height: 1440, scale: 1, isMain: true, isBuiltin: false, hasNotch: false, notchWidth: 179, notchHeight: 32, notchCenterX: 2560, menuBarHeight: 30 };
  const laptop = { ...display, x: 5120, y: -93, width: 1800, height: 1169, isMain: false, isBuiltin: true, hasNotch: true, notchWidth: 220, notchHeight: 38, notchCenterX: 900, menuBarHeight: 38 };
  const all = stages([laptop, display]);
  expect(all[0]).toMatchObject({ x: 5120, y: 364, bar: 38, menu: true, notch: { width: 220, middle: 900 } });
  expect(all[1]).toMatchObject({ x: 0, y: 0, bar: 30, menu: true, notch: null });
  expect(stageOf(all, { x: 5120, y: 402, width: 1800, height: 1131 })).toBe(all[0]);
  expect(stageOf(all, { x: 0, y: 30, width: 5120, height: 1410 })).toBe(all[1]);
  expect(stageOf(all, { x: 9000, y: 0, width: 100, height: 100 })).toBeUndefined();
  expect(stages([{ ...display, menuBarHeight: 0 }])[0]).toMatchObject({ bar: 32, menu: false });
  expect(stages([])).toEqual([]);
});
