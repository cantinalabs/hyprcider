// where the shell gets what it shows on macos
import { dlopen, ptr } from "bun:ffi";
import { existsSync, mkdirSync, readdirSync } from "node:fs";
import { homedir } from "node:os";
import { basename, join } from "node:path";
import { useEffect, useInterval, useNetwork, useScreen, useState, useWindows } from "quickzsh";
import { countdown } from "./logic";
import { readJson, settings, STATE_DIR, useSettings, writeJson } from "./settings";
import { store, useStore } from "./store";
import { adaptTo } from "./theme";

export async function run(command: string[]): Promise<string> {
  try {
    const child = Bun.spawn(command, { stdout: "pipe", stderr: "ignore" });
    const text = await new Response(child.stdout).text();
    return (await child.exited) === 0 ? text.trimEnd() : "";
  } catch {
    return "";
  }
}
export const start = (...command: string[]) => void run(command);
export const open = (...what: string[]) => start("open", ...what);
export const openPane = (pane: string) => open(`x-apple.systempreferences:${pane}`);
const script = (lines: string) => run(["osascript", "-e", lines]);
const jxa = (code: string, ...args: string[]) => run(["osascript", "-l", "JavaScript", "-e", code, ...args]);

// music

export interface Track {
  app: "Spotify" | "Music";
  playing: boolean;
  title: string;
  artist: string;
  album: string;
  cover: string;
  duration: number; // seconds
  position: number;
  at: number; // when the position was read
}
export const track = store<Track | null>(null);
const FIELD = "\u001f";

export function parseTrack(app: Track["app"], text: string, now = Date.now()): (Track & { id: string }) | null {
  const [state, id, title, artist, album, duration, position, cover = ""] = text.split(FIELD);
  if (!title || (state !== "playing" && state !== "paused")) return null;
  const number = (value = "") => Number(value.replace(",", ".")) || 0; // some languages write a comma
  return {
    app,
    id: id ?? "",
    playing: state === "playing",
    title,
    artist: artist ?? "",
    album: album ?? "",
    cover,
    duration: app === "Spotify" ? number(duration) / 1000 : number(duration),
    position: number(position),
    at: now,
  };
}

let coverOf = "";
let coverFile = "";
async function musicCover(id: string): Promise<string> {
  if (coverOf === id) return coverFile;
  coverOf = id;
  coverFile = "";
  mkdirSync(STATE_DIR, { recursive: true });
  const file = join(STATE_DIR, `cover-${id.replace(/\W/g, "")}.img`);
  const saved = await script(`tell application "Music" to set d to raw data of artwork 1 of current track
set f to open for access POSIX file ${JSON.stringify(file)} with write permission
set eof f to 0
write d to f
close access f
return "saved"`);
  for (const old of readdirSync(STATE_DIR)) if (/^cover-.*\.img$/.test(old) && join(STATE_DIR, old) !== file) await Bun.file(join(STATE_DIR, old)).delete();
  return (coverFile = saved === "saved" && coverOf === id ? file : "");
}

async function readTrack(running: Track["app"][]): Promise<Track | null> {
  let paused: Track | null = null;
  for (const app of running) {
    const text = await script(`set s to character id 31
tell application "${app}"
set t to current track
return (player state as text) & s & (${app === "Spotify" ? "id" : "persistent ID"} of t) & s & (name of t) & s & (artist of t) & s & (album of t) & s & (duration of t) & s & player position${app === "Spotify" ? " & s & (artwork url of t)" : ""}
end tell`);
    const found = parseTrack(app, text);
    if (!found) continue;
    if (app === "Music") found.cover = await musicCover(found.id);
    if (found.playing) return found;
    paused ??= found;
  }
  return paused;
}

export function player(action: "playpause" | "next track" | "previous track") {
  const now = track.get();
  if (!now) return;
  if (action === "playpause") track.set({ ...now, playing: !now.playing, position: played(now), at: Date.now() });
  void script(`tell application "${now.app}" to ${action}`).then(() => refreshTrack());
}
export function seek(share: number) {
  const now = track.get();
  if (!now) return;
  const position = share * now.duration;
  track.set({ ...now, position, at: Date.now() });
  void script(`tell application "${now.app}" to set player position to ${position.toFixed(1)}`);
}
export const played = (now: Track) => Math.min(now.duration, now.position + (now.playing ? (Date.now() - now.at) / 1000 : 0));

let players: Track["app"][] = [];
let reading = false;
async function refreshTrack() {
  if (reading) return;
  reading = true;
  try {
    track.set(players.length ? await readTrack(players) : null);
  } finally {
    reading = false;
  }
}

// weather

export interface Weather {
  place: string;
  temperature: number;
  feels: number;
  description: string;
  symbol: string;
  low: number;
  high: number;
  humidity: number;
  wind: string;
  hours: { hour: number; temperature: number; symbol: string; rain: number }[];
}
export const weather = store<Weather | null>(null);

const SYMBOLS: [number[], string, string][] = [
  [[113], "sun.max.fill", "moon.stars.fill"],
  [[116], "cloud.sun.fill", "cloud.moon.fill"],
  [[119, 122], "cloud.fill", "cloud.fill"],
  [[143, 248, 260], "cloud.fog.fill", "cloud.fog.fill"],
  [[176, 263, 266, 293, 296, 353], "cloud.sun.rain.fill", "cloud.moon.rain.fill"],
  [[299, 302, 305, 308, 356, 359], "cloud.heavyrain.fill", "cloud.heavyrain.fill"],
  [[281, 284, 311, 314, 317, 320, 350, 362, 365, 374, 377, 182, 185], "cloud.sleet.fill", "cloud.sleet.fill"],
  [[179, 227, 230, 323, 326, 329, 332, 335, 338, 368, 371], "cloud.snow.fill", "cloud.snow.fill"],
  [[200, 386, 389, 392, 395], "cloud.bolt.rain.fill", "cloud.bolt.rain.fill"],
];
const symbolOf = (code: number, day: boolean) => {
  const found = SYMBOLS.find(([codes]) => codes.includes(code));
  return found ? found[day ? 1 : 2] : "cloud.fill";
};
const clockMinutes = (text = "") => {
  const [, hour, minute, half] = /(\d+):(\d+) ([AP])M/.exec(text) ?? [];
  return hour ? (Number(hour) % 12) * 60 + Number(minute) + (half === "P" ? 720 : 0) : Number.NaN;
};

export function parseWeather(data: any, fahrenheit: boolean, now = new Date()): Weather | null {
  const current = data?.current_condition?.[0];
  const today = data?.weather?.[0];
  if (!current || !today) return null;
  const unit = fahrenheit ? "F" : "C";
  const local = clockMinutes(current.localObsDateTime);
  const minutes = Number.isNaN(local) ? now.getHours() * 60 + now.getMinutes() : local;
  const [rise, set] = [clockMinutes(today.astronomy?.[0]?.sunrise), clockMinutes(today.astronomy?.[0]?.sunset)];
  const day = Number.isNaN(rise) || Number.isNaN(set) || (minutes >= rise && minutes < set);
  const blocks = [today, data.weather[1]].flatMap((entry, index) =>
    (entry?.hourly ?? []).map((block: any) => ({ hour: Number(block.time) / 100 + index * 24, block })),
  );
  return {
    place: data.nearest_area?.[0]?.areaName?.[0]?.value ?? "",
    temperature: Number(current[`temp_${unit}`]),
    feels: Number(current[`FeelsLike${unit}`]),
    description: String(current.weatherDesc?.[0]?.value ?? "").trim(),
    symbol: symbolOf(Number(current.weatherCode), day),
    low: Number(today[`mintemp${unit}`]),
    high: Number(today[`maxtemp${unit}`]),
    humidity: Number(current.humidity),
    wind: fahrenheit ? `${current.windspeedMiles} mph` : `${current.windspeedKmph} km/h`,
    hours: blocks
      .filter(({ hour }) => hour * 60 > minutes)
      .slice(0, 6)
      .map(({ hour, block }) => ({
        hour: hour % 24,
        temperature: Number(block[`temp${unit}`]),
        symbol: symbolOf(Number(block.weatherCode), hour % 24 >= 6 && hour % 24 < 21),
        rain: Number(block.chanceofrain),
      })),
  };
}

export async function refreshWeather() {
  const { weather: wanted, weatherPlace, fahrenheit } = settings.get();
  if (!wanted) return weather.set(null);
  try {
    const answer = await fetch(`https://wttr.in/${encodeURIComponent(weatherPlace.trim())}?format=j1`, { signal: AbortSignal.timeout(15000) });
    const next = parseWeather(await answer.json(), fahrenheit);
    if (next) weather.set(next);
  } catch {} // the last good reading stays
}

// github

export const github = store<number[]>([]); // a level for every day
export const parseGithub = (page: string): number[] =>
  [...page.matchAll(/<td\b[^>]*data-date="([\d-]+)"[^>]*>/g)]
    .map(([tag, date]) => ({ date: date!, level: Number(/data-level="(\d)"/.exec(tag)?.[1] ?? 0) }))
    .sort((a, b) => (a.date < b.date ? -1 : 1))
    .map(({ level }) => Math.min(4, level));

async function refreshGithub() {
  const user = settings.get().githubUser;
  if (!/^[\w-]+$/.test(user)) return github.set([]);
  try {
    const answer = await fetch(`https://github.com/users/${user}/contributions`, { signal: AbortSignal.timeout(15000) });
    const days = answer.ok ? parseGithub(await answer.text()) : [];
    if (days.length) github.set(days);
  } catch {}
}

// wifi and bluetooth

export const wifi = store({ device: "", on: false, name: "" });
export const bluetooth = store({ on: false, devices: [] as { name: string; battery: string }[] });

export async function refreshWifi() {
  const device = wifi.get().device || /Port: (?:Wi-Fi|AirPort)\nDevice: (\S+)/.exec(await run(["networksetup", "-listallhardwareports"]))?.[1] || "";
  if (!device) return;
  const [power, summary] = await Promise.all([run(["networksetup", "-getairportpower", device]), run(["ipconfig", "getsummary", device])]);
  const name = /^\s*SSID : (.+)$/m.exec(summary)?.[1] ?? "";
  // newer systems hide the name from apps without the location permission
  wifi.set({ device, on: / On$/.test(power), name: name.includes("redacted") ? "" : name });
}

export function parseBluetooth(text: string) {
  const report = JSON.parse(text).SPBluetoothDataType?.[0] ?? {};
  const devices = (report.device_connected ?? []).flatMap((entry: Record<string, Record<string, string>>) =>
    Object.entries(entry).map(([name, facts]) => ({ name, battery: facts.device_batteryLevelMain ?? facts.device_batteryLevelLeft ?? "" })),
  );
  return { on: report.controller_properties?.controller_state === "attrib_on", devices };
}
export async function refreshBluetooth() {
  try {
    bluetooth.set(parseBluetooth(await run(["system_profiler", "SPBluetoothDataType", "-json"])));
  } catch {}
}

export async function toggleWifi() {
  const now = wifi.get();
  if (!now.device) return;
  wifi.set({ ...now, on: !now.on });
  await run(["networksetup", "-setairportpower", now.device, now.on ? "off" : "on"]);
  setTimeout(refreshWifi, 1500);
}
export async function toggleBluetooth() {
  const now = bluetooth.get();
  bluetooth.set({ ...now, on: !now.on });
  // a separate process since macos ends one that may not use bluetooth
  await run([process.execPath, "run", join(import.meta.dir, "bluetooth.ts"), now.on ? "0" : "1"]);
  setTimeout(refreshBluetooth, 1500);
}

// sound and light

export const setVolume = (percent: number) => void script(`set volume output volume ${Math.round(Math.max(0, Math.min(100, percent)))}`);
export const toggleMute = () => void script("set volume output muted not (output muted of (get volume settings))");
export const microphone = store(100);
let loudness = 75;
export const refreshMicrophone = async () => {
  const level = Number(await script("input volume of (get volume settings)"));
  if (Number.isFinite(level)) microphone.set(level);
};
export function toggleMicrophone() {
  const now = microphone.get();
  if (now > 0) loudness = now;
  microphone.set(now > 0 ? 0 : loudness);
  void script(`set volume input volume ${microphone.get()}`);
}

export const brightness = store(-1); // below 0 there is no display to dim
const light = (() => {
  try {
    return dlopen("/System/Library/PrivateFrameworks/DisplayServices.framework/DisplayServices", {
      DisplayServicesGetBrightness: { args: ["u32", "ptr"], returns: "i32" },
      DisplayServicesSetBrightness: { args: ["u32", "f32"], returns: "i32" },
    }).symbols;
  } catch {
    return null;
  }
})();
let panelId = 0;
export function refreshBrightness() {
  const level = new Float32Array(1);
  brightness.set(light && panelId && light.DisplayServicesGetBrightness(panelId, ptr(level)) === 0 ? level[0]! : -1);
}
export function setBrightness(level: number) {
  if (!light || !panelId) return;
  light.DisplayServicesSetBrightness(panelId, Math.max(0.02, Math.min(1, level)));
  brightness.set(level);
}

export const awake = store(false);
let caffeine: ReturnType<typeof Bun.spawn> | null = null;
export function toggleAwake() {
  if (caffeine) caffeine.kill();
  caffeine = caffeine ? null : Bun.spawn(["caffeinate", "-di", "-w", String(process.pid)]);
  awake.set(caffeine !== null);
}

export const toggleDark = () => void script('tell application "System Events" to tell appearance preferences to set dark mode to not dark mode');

// session

export const SESSION = [
  { id: "lock", icon: "lock.fill", label: "Lock", destructive: false },
  { id: "suspend", icon: "moon.fill", label: "Suspend", destructive: false },
  { id: "logout", icon: "rectangle.portrait.and.arrow.right", label: "Log out", destructive: true },
  { id: "reboot", icon: "arrow.clockwise", label: "Restart", destructive: true },
  { id: "shutdown", icon: "power", label: "Shut down", destructive: true },
];
export function session(id: string) {
  const event = { logout: "aevtrlgo", reboot: "aevtrrst", shutdown: "aevtrsdn" }[id];
  if (event) return void script(`tell application "loginwindow" to «event ${event}»`);
  if (id === "suspend") return start("pmset", "sleepnow");
  if (id !== "lock") return;
  try {
    dlopen("/System/Library/PrivateFrameworks/login.framework/login", { SACLockScreenImmediate: { args: [], returns: "i32" } }).symbols.SACLockScreenImmediate();
  } catch {
    start("pmset", "displaysleepnow");
  }
}

// timer

export interface Countdown {
  duration: number;
  left: number; // while held
  end: number; // 0 while held
  label: string;
}
const TIMER_FILE = join(STATE_DIR, "timer.json");
const savedTimer = readJson<Countdown>(TIMER_FILE);
export const timer = store<Countdown | null>(savedTimer && (savedTimer.end === 0 || savedTimer.end > Date.now()) ? savedTimer : null);
timer.watch((now) => writeJson(TIMER_FILE, now));
export const remaining = (now: Countdown) => (now.end ? Math.max(0, now.end - Date.now()) : now.left);
export const startTimer = (ms: number, label = "") => timer.set({ duration: ms, left: ms, end: Date.now() + ms, label });
export const holdTimer = () => timer.set((now) => now && (now.end ? { ...now, left: remaining(now), end: 0 } : { ...now, end: Date.now() + now.left }));
export const restartTimer = () => timer.set((now) => now && { ...now, left: now.duration, end: Date.now() + now.duration });
export const stopTimer = () => timer.set(null);
export const timerText = (now: Countdown) => countdown(remaining(now));

export interface Notice {
  id: number;
  icon: string;
  title: string;
  text: string;
  at: Date;
}
export const notices = store<Notice[]>([]);
let noticeId = 0;
export const notify = (icon: string, title: string, text: string) => notices.set((now) => [{ id: ++noticeId, icon, title, text, at: new Date() }, ...now].slice(0, 20));

// tasks

export interface Task {
  id: number;
  text: string;
  done: boolean;
}
const TASKS_FILE = join(STATE_DIR, "tasks.json");
const savedTasks = readJson<Task[]>(TASKS_FILE);
export const tasks = store<Task[]>(Array.isArray(savedTasks) ? savedTasks : []);
tasks.watch((now) => writeJson(TASKS_FILE, now));
export const addTask = (text: string) => tasks.set((now) => [...now, { id: Math.max(0, ...now.map((task) => task.id)) + 1, text, done: false }]);
export const toggleTask = (id: number) => tasks.set((now) => now.map((task) => (task.id === id ? { ...task, done: !task.done } : task)));
export const removeTask = (id: number) => tasks.set((now) => now.filter((task) => task.id !== id));

// apps

export interface App {
  name: string;
  path: string;
}
const APP_DIRS = ["/Applications", "/Applications/Utilities", "/System/Applications", "/System/Applications/Utilities", join(homedir(), "Applications")];
export const FINDER = "/System/Library/CoreServices/Finder.app";
export function findApps(): App[] {
  const paths = APP_DIRS.flatMap((dir) => {
    try {
      return readdirSync(dir).filter((name) => name.endsWith(".app")).map((name) => join(dir, name));
    } catch {
      return [];
    }
  });
  return [FINDER, ...paths].map((path) => ({ path, name: basename(path, ".app") })).sort((a, b) => a.name.localeCompare(b.name));
}
const LAUNCHES_FILE = join(STATE_DIR, "launches.json");
export const launches = store<Record<string, number>>(readJson(LAUNCHES_FILE) ?? {});
export function launch(path: string) {
  open(path);
  launches.set((now) => ({ ...now, [path]: (now[path] ?? 0) + 1 }));
  writeJson(LAUNCHES_FILE, launches.get());
}

// wallpaper

export const wallpaper = store("");
const SCREENS = 'ObjC.import("AppKit"); const w = $.NSWorkspace.sharedWorkspace, s = $.NSScreen.screens.js;';
export async function refreshWallpaper() {
  // macos keeps showing a picture whose file is gone
  const paths = (await jxa(`${SCREENS} s.map(x => w.desktopImageURLForScreen(x).path.js).join("\\n")`)).split("\n");
  const path = paths.find((one) => /\.(jpe?g|png|heic|webp|tiff?|bmp|gif)$/i.test(one) && existsSync(one)) ?? "";
  if (path === wallpaper.get()) return;
  wallpaper.set(path);
  if (path) await adaptTo(path);
}
export async function setWallpaper(path: string) {
  await jxa(`${SCREENS} function run(a) { s.forEach(x => w.setDesktopImageURLForScreenOptionsError($.NSURL.fileURLWithPath(a[0]), x, $(), null)); }`, path);
  await refreshWallpaper();
}
export function findWallpapers(folder: string): string[] {
  const dir = folder.replace(/^~(?=\/|$)/, homedir());
  try {
    return readdirSync(dir).filter((name) => /\.(jpe?g|png|heic|webp|tiff?)$/i.test(name)).sort().map((name) => join(dir, name));
  } catch {
    return [];
  }
}

// a small copy so a folder of photos doesnt fill the memory
const THUMBS = join(STATE_DIR, "thumbs");
const thumbs = new Map<string, Promise<string>>();
export function thumb(path: string): Promise<string> {
  let made = thumbs.get(path);
  if (!made) {
    const file = join(THUMBS, `${Bun.hash(`${path} ${Bun.file(path).lastModified}`).toString(36)}.jpg`);
    mkdirSync(THUMBS, { recursive: true });
    made = existsSync(file) ? Promise.resolve(file) : run(["sips", "-Z", "640", "-s", "format", "jpeg", path, "--out", file]).then(() => (existsSync(file) ? file : ""));
    thumbs.set(path, made);
  }
  return made;
}
export function useThumb(path: string): string {
  const [small, setSmall] = useState("");
  useEffect(() => {
    if (!path) return setSmall("");
    let gone = false;
    void thumb(path).then((file) => gone || setSmall(file));
    return () => void (gone = true);
  }, [path]);
  return small;
}

// keeps all of the above fresh and shows nothing
export function Sources() {
  const { apps } = useWindows();
  const { connected, interfaceName } = useNetwork();
  const { displays } = useScreen();
  const { weather: wanted, weatherPlace, fahrenheit, githubUser } = useSettings();
  const now = useStore(timer);

  players = (["Spotify", "Music"] as const).filter((name) => apps.some((app) => basename(app.path) === `${name}.app`));
  panelId = displays.find((display) => display.isBuiltin)?.id ?? 0;

  useEffect(() => void refreshTrack(), [players.join()]);
  useEffect(() => void refreshWeather(), [wanted, weatherPlace, fahrenheit, connected]);
  useEffect(() => void refreshGithub(), [githubUser]);
  useEffect(() => void refreshWifi(), [connected, interfaceName]);
  useEffect(refreshBrightness, [panelId]);
  useEffect(() => {
    void refreshBluetooth();
    void refreshWallpaper();
    return () => caffeine?.kill();
  }, []);
  useInterval(() => players.length > 0 && void refreshTrack(), 2000);
  useInterval(refreshWallpaper, 60_000);
  useInterval(refreshBluetooth, 120_000);
  useInterval(refreshWeather, 1_800_000);
  useInterval(refreshGithub, 3_600_000);

  useEffect(() => {
    if (!now?.end) return;
    const done = setTimeout(() => {
      stopTimer();
      notify("timer", now.label || "Timer", "Time is up");
      start("afplay", "/System/Library/Sounds/Glass.aiff");
    }, Math.max(0, now.end - Date.now()));
    return () => clearTimeout(done);
  }, [now]);
  return null;
}
