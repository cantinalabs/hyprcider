// what the user chose kept in ~/.config/quickzsh/imposter.json
import { existsSync, mkdirSync, readFileSync, renameSync, watch, writeFileSync } from "node:fs";
import { homedir } from "node:os";
import { dirname, join } from "node:path";
import { store, useStore } from "./store";

export const BAR_STYLES = ["grouped", "island"] as const;
export const WORKSPACE_STYLES = ["dots", "bars", "rings", "numbers", "roman", "kanji", "greek"] as const;
export const WIDGETS = ["clock", "calendar", "weather", "media", "stats", "battery", "volume", "timer", "tasks", "github"] as const;
export type BarStyle = (typeof BAR_STYLES)[number];
export type WorkspaceStyle = (typeof WORKSPACE_STYLES)[number];
export type WidgetName = (typeof WIDGETS)[number];
export type ChipName = "attention" | "network" | "bluetooth" | "volume" | "battery" | "stats" | "weather" | "timer";

export interface Settings {
  palette: string; // adaptive takes its colours from the wallpaper
  surface: "classic" | "glass"; // glass is for the widgets
  font: string; // empty is the system font
  barStyle: BarStyle;
  islandAttached: boolean;
  workspaceStyle: WorkspaceStyle;
  workspaceCount: number; // these always show
  chips: ChipName[];
  clock24: boolean;
  clockSeconds: boolean;
  clockDate: boolean;
  widgets: WidgetName[]; // on the desktop from the top right
  weather: boolean; // asks wttr.in
  weatherPlace: string; // empty finds the place by ip address
  fahrenheit: boolean;
  githubUser: string;
  wallpapers: string; // the folder the appearance panel shows
  keys: Record<string, string>; // a panel and its shortcut such as "launcher": "alt+space"
}

export const DEFAULTS: Settings = {
  palette: "adaptive",
  surface: "classic",
  font: "",
  barStyle: "grouped",
  islandAttached: false,
  workspaceStyle: "dots",
  workspaceCount: 5,
  chips: ["attention", "network", "bluetooth", "volume", "battery"],
  clock24: true,
  clockSeconds: false,
  clockDate: false,
  widgets: ["clock", "calendar", "weather", "media", "stats"],
  weather: true,
  weatherPlace: "",
  fahrenheit: false,
  githubUser: "",
  wallpapers: "~/Pictures",
  keys: {},
};

export const CONFIG = join(process.env.IMPOSTER_CONFIG_DIR || join(homedir(), ".config/quickzsh"), "imposter.json");
export const STATE_DIR = process.env.IMPOSTER_STATE_DIR || join(homedir(), "Library/Application Support/imposter");

export function readJson<T>(path: string): T | null {
  try {
    return JSON.parse(readFileSync(path, "utf8")) as T;
  } catch {
    return null;
  }
}

export function writeJson(path: string, value: unknown) {
  mkdirSync(dirname(path), { recursive: true });
  writeFileSync(`${path}.new`, `${JSON.stringify(value, null, 2)}\n`);
  renameSync(`${path}.new`, path);
}

// a value of the wrong kind falls back to the default
export function clean(raw: unknown): Settings {
  const out: Record<string, unknown> = { ...DEFAULTS };
  if (raw && typeof raw === "object" && !Array.isArray(raw)) {
    for (const [key, value] of Object.entries(raw)) {
      const known = (DEFAULTS as unknown as Record<string, unknown>)[key];
      if (known === undefined || value === null || typeof value !== typeof known || Array.isArray(value) !== Array.isArray(known)) continue;
      out[key] = value;
    }
  }
  const settings = out as unknown as Settings;
  const oneOf = <T extends string>(value: T, all: readonly T[], or: T) => (all.includes(value) ? value : or);
  const within = (value: number, low: number, high: number) => Math.max(low, Math.min(high, Math.round(value)));
  return {
    ...settings,
    surface: oneOf(settings.surface, ["classic", "glass"], "classic"),
    barStyle: oneOf(settings.barStyle, BAR_STYLES, "grouped"),
    workspaceStyle: oneOf(settings.workspaceStyle, WORKSPACE_STYLES, "dots"),
    widgets: settings.widgets.filter((name) => WIDGETS.includes(name)),
    workspaceCount: within(settings.workspaceCount, 0, 10),
    keys: Object.fromEntries(Object.entries(settings.keys).filter(([, key]) => typeof key === "string" && key)),
  };
}

export const settings = store<Settings>(clean(readJson(CONFIG)));
export const useSettings = () => useStore(settings);

export function change(patch: Partial<Settings>) {
  // a file that doesnt parse is left for its owner to mend
  if (existsSync(CONFIG) && readJson(CONFIG) === null) {
    console.error(`imposter: ${CONFIG} isn't valid JSON, so the change wasn't saved`);
  } else {
    writeJson(CONFIG, { ...readJson<object>(CONFIG), ...patch });
  }
  settings.set((now) => clean({ ...now, ...patch }));
}

export function watchSettings(): () => void {
  if (!existsSync(dirname(CONFIG))) return () => {};
  const watcher = watch(dirname(CONFIG), (_event, name) => {
    if (name !== "imposter.json") return;
    const raw = readJson(CONFIG);
    const next = clean(raw);
    if ((raw || !existsSync(CONFIG)) && JSON.stringify(next) !== JSON.stringify(settings.get())) settings.set(next);
  });
  return () => watcher.close();
}
