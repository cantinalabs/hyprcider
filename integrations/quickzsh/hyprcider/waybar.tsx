/** @jsxImportSource quickzsh */
import { existsSync, readFileSync } from "node:fs";
import { homedir } from "node:os";
import { dirname, isAbsolute, join } from "node:path";
import { HyprciderBar, type HyprciderBarColors, type HyprciderBarProps, type ModuleName, type ModuleOptions, type ModuleStyle } from "./bar";
import type { HyprciderMonitor } from "./connector";
import type { Icons } from "./format";

type Json = Record<string, any>;

export interface WaybarBar extends HyprciderBarProps {
  outputs: string[]; // empty is every display
}
export interface Waybar {
  bars: WaybarBar[];
  skipped: string[]; // what has no match here
}

const TYPES: Record<string, ModuleName> = {
  "hyprland/workspaces": "workspaces",
  "sway/workspaces": "workspaces",
  "wlr/workspaces": "workspaces",
  "ext/workspaces": "workspaces",
  "hyprland/window": "window",
  "sway/window": "window",
  "hyprland/submap": "submap",
  "sway/mode": "submap",
  "sway/scratchpad": "scratchpad",
  clock: "clock",
  battery: "battery",
  cpu: "cpu",
  memory: "memory",
  disk: "disk",
  network: "network",
  pulseaudio: "volume",
  wireplumber: "volume",
};
const FORMATS: Partial<Record<ModuleName, string>> = {
  workspaces: "{name}",
  window: "{title}",
  submap: "{}",
  scratchpad: "{icon} {count}",
  clock: "{:%H:%M}",
  battery: "{capacity}%",
  cpu: "{usage}%",
  memory: "{}%",
  disk: "{}%",
  network: "{ifname}",
  volume: "{volume}%",
};

const absolute = (path: string, from: string) => {
  const full = path.replace(/^~(?=\/|$)/, homedir()).replace(/^\$(?:\{HOME\}|HOME)/, homedir()).replace(/^\$(?:\{XDG_CONFIG_HOME\}|XDG_CONFIG_HOME)/, process.env.XDG_CONFIG_HOME || join(homedir(), ".config"));
  return isAbsolute(full) ? full : join(from, full);
};

// json with comments and commas too many
export function parseJsonc(text: string): any {
  const plain = text.replace(/"(?:\\.|[^"\\])*"|\/\/[^\n]*|\/\*[\s\S]*?\*\//g, (part) => (part[0] === '"' ? part : " "));
  return JSON.parse(plain.replace(/"(?:\\.|[^"\\])*"|,(?=\s*[}\]])/g, (part) => (part === "," ? "" : part)));
}

function readBar(bar: Json, dir: string, depth = 0): Json {
  const from = [bar.include ?? []].flat();
  let all: Json = {};
  if (depth < 8)
    for (const file of from) {
      const path = absolute(String(file), dir);
      // the first to set something wins as in waybar
      if (existsSync(path)) all = { ...readBar(parseJsonc(readFileSync(path, "utf8")), dirname(path), depth + 1), ...all };
    }
  return { ...all, ...bar };
}

const NAMED: Record<string, string> = { transparent: "#00000000", black: "#000000", white: "#ffffff", red: "#ff0000", green: "#008000", blue: "#0000ff", yellow: "#ffff00", orange: "#ffa500", gray: "#808080", grey: "#808080" };
const hex = (value: number) => Math.round(Math.min(255, Math.max(0, value))).toString(16).padStart(2, "0");

export class WaybarStyle {
  private names: Record<string, string> = {};
  private rules: { selector: string; values: Record<string, string> }[] = [];

  constructor(path?: string) {
    if (path && existsSync(path)) this.read(readFileSync(path, "utf8"), dirname(path));
  }

  read(css: string, dir = "", depth = 0) {
    const text = css.replace(/\/\*[\s\S]*?\*\//g, "");
    const rest = text.replace(/@import\s+(?:url\()?\s*["']?([^"');]+)["']?\s*\)?\s*;/g, (_all, file: string) => {
      const path = absolute(file.trim(), dir);
      if (depth < 8 && existsSync(path)) this.read(readFileSync(path, "utf8"), dirname(path), depth + 1);
      return "";
    });
    const plain = rest
      .replace(/@define-color\s+([\w-]+)\s+([^;]+);/g, (_all, name: string, value: string) => {
        this.names[name] = value.trim();
        return "";
      })
      .replace(/@[\w-]+[^{};]*\{(?:[^{}]*\{[^{}]*\})*[^{}]*\}/g, ""); // keyframes
    for (const [, selectors = "", body = ""] of plain.matchAll(/([^{}]+)\{([^{}]*)\}/g)) {
      const values: Record<string, string> = {};
      for (const [, name = "", value = ""] of body.matchAll(/([\w-]+)\s*:\s*([^;]+)/g)) values[name] = value.replace(/!important/, "").trim();
      for (const selector of selectors.split(",")) this.rules.push({ selector: selector.trim().replace(/\s*>\s*|\s+/g, " ").replace(/^window#waybar/, "#waybar"), values });
    }
  }

  // later rules win and later selectors win over earlier ones
  values(...selectors: string[]): Record<string, string> {
    return Object.assign({}, ...selectors.flatMap((wanted) => this.rules.filter(({ selector }) => selector === wanted).map(({ values }) => values)));
  }

  color(value: string | undefined, depth = 0): string | undefined {
    if (!value || depth > 8) return undefined;
    const text = value.trim();
    if (text.startsWith("@")) return this.color(this.names[text.slice(1)], depth + 1);
    if (/^#[\da-f]+$/i.test(text)) {
      const digits = text.length < 6 ? [...text.slice(1)].map((digit) => digit + digit).join("") : text.slice(1);
      return digits.length === 6 || digits.length === 8 ? `#${digits.toLowerCase()}` : undefined;
    }
    const alpha = /^alpha\((.+),\s*([\d.]+)\s*\)$/.exec(text);
    if (alpha) {
      const color = this.color(alpha[1], depth + 1);
      return color && color.slice(0, 7) + hex((color.length > 7 ? Number.parseInt(color.slice(7), 16) : 255) * Number(alpha[2]));
    }
    const rgb = /^rgba?\(([^)]+)\)$/.exec(text);
    if (rgb) {
      const parts = rgb[1]!.split(/[\s,/]+/).filter(Boolean);
      const [r = 0, g = 0, b = 0] = parts.map((part) => (part.endsWith("%") ? Number.parseFloat(part) * 2.55 : Number(part)));
      const a = parts[3] === undefined ? 1 : parts[3].endsWith("%") ? Number.parseFloat(parts[3]) / 100 : Number(parts[3]);
      return [r, g, b, a].some(Number.isNaN) ? undefined : `#${hex(r)}${hex(g)}${hex(b)}${a < 1 ? hex(a * 255) : ""}`;
    }
    return NAMED[text.toLowerCase()];
  }

  look(...selectors: string[]): ModuleStyle {
    const values = this.values(...selectors);
    const pixels = (value?: string) => (value && /^[\d.]+(px|pt)?$/.test(value) ? Number.parseFloat(value) * (value.endsWith("pt") ? 4 / 3 : 1) : undefined);
    const sides = values.padding?.split(/\s+/);
    const font = values["font-family"]?.split(",")[0]?.replace(/["']/g, "").trim();
    const weight = values["font-weight"];
    const style: ModuleStyle = {
      color: this.color(values.color),
      background: this.color(values["background-color"]) ?? this.color(values.background),
      radius: pixels(values["border-radius"]?.split(/\s+/)[0]),
      paddingX: pixels(values["padding-left"]) ?? pixels(sides?.[1] ?? sides?.[0]),
      font: font && !/^(monospace|sans-serif|serif)$/.test(font) ? font : undefined,
      size: pixels(values["font-size"]),
      weight: weight === "bold" || Number(weight) >= 700 ? "bold" : undefined,
    };
    return Object.fromEntries(Object.entries(style).filter(([, value]) => value !== undefined));
  }
}

function persistentOf(value: Json | undefined): number[] {
  const every = value?.["*"];
  if (Array.isArray(every)) return every.map(Number).filter((id) => id > 0);
  if (typeof every === "number") return Array.from({ length: Math.min(every, 20) }, (_, index) => index + 1);
  return Object.entries(value ?? {}).filter(([name, on]) => Number(name) > 0 && Array.isArray(on) && on.length === 0).map(([name]) => Number(name));
}

function toModule(name: string, bar: Json, style: WaybarStyle): ModuleOptions | null {
  const [kind = "", suffix] = name.split("#");
  const options: Json = bar[name] ?? {};
  const known = TYPES[kind];
  // text that never changes needs no script
  const fixed = kind.startsWith("custom/") && !options.exec && typeof options.format === "string" && !/\{(?!\{)/.test(options.format);
  if (!known && !fixed) return null;
  const type = known ?? "text";
  const id = `#${kind.replace(/^(hyprland|sway|wlr|ext)\//, "").replace("/", "-")}`;
  const names = suffix ? [id, `${id}.${suffix}`] : [id];
  const formats: Record<string, string> = {};
  for (const [key, value] of Object.entries(options)) if (/^format-(?!icons$|alt)/.test(key) && typeof value === "string") formats[key.slice(7)] = value;
  const styles: Record<string, ModuleStyle> = {};
  const states = type === "workspaces" ? ["active", "focused", "urgent", "visible", "empty"] : [...Object.keys(options.states ?? {}), "charging", "plugged", "full", "muted", "wifi", "ethernet", "disconnected"];
  for (const state of states) {
    const look = type === "workspaces" ? style.look(`${id} button.${state}`) : style.look(...names.map((one) => `${one}.${state}`));
    if (Object.keys(look).length > 0) styles[state === "focused" ? "active" : state] = look;
  }
  if (type === "workspaces") styles.normal = style.look("button", `${id} button`);
  const icons: Icons | undefined = options["format-icons"];
  return {
    type,
    format: String(options.format ?? FORMATS[type] ?? "{}"),
    formats,
    icons,
    states: options.states,
    style: style.look(...names),
    styles,
    maxLength: options["max-length"],
    ...(type === "workspaces" && {
      persistent: persistentOf(options["persistent-workspaces"] ?? options.persistent_workspaces),
      everyDisplay: options["all-outputs"] === true,
    }),
  };
}

export function fromWaybar(folder = "~/.config/waybar"): Waybar {
  const dir = absolute(folder, homedir());
  const file = ["config.jsonc", "config"].map((name) => join(dir, name)).find((path) => existsSync(path));
  if (!file) return { bars: [], skipped: [] };
  const skipped = new Set<string>();
  try {
    const style = new WaybarStyle(join(dir, "style.css"));
    const base = style.look("*", "#waybar");
    const accent = style.look("#workspaces button.active").background ?? style.look("#workspaces button.active").color;
    const colors: Partial<HyprciderBarColors> = { bar: base.background, text: base.color, accent: accent && !accent.endsWith("00") ? accent : undefined };
    const used: Record<string, number> = {};
    const bars = [parseJsonc(readFileSync(file, "utf8"))].flat().map((raw: Json, index): WaybarBar => {
      const bar = readBar(raw, dir);
      const modules = (names: unknown, depth = 0): ModuleOptions[] =>
        (Array.isArray(names) ? names : []).flatMap((name) => {
          if (typeof name !== "string") return [];
          if (name.startsWith("group/") && depth < 8) return modules(bar[name]?.modules, depth + 1);
          const module = toModule(name, bar, style);
          if (!module) skipped.add(name);
          return module ?? [];
        });
      if (bar.position === "left" || bar.position === "right") skipped.add(`position ${bar.position}`);
      const position = bar.position === "bottom" ? "bottom" : "top";
      const height = Math.max(20, Number(bar.height) || 30);
      const margin = Number(bar[`margin-${position}`] ?? String(bar.margin ?? 0).split(/\s+/)[0]) || 0;
      const outputs = [bar.output ?? []].flat().map(String);
      const edge = `${position} ${outputs.join()}`;
      const offset = used[edge] ?? 0;
      used[edge] = offset + height + margin;
      return {
        id: `waybar-${index}`,
        position,
        height,
        margin,
        offset,
        outputs,
        radius: base.radius ?? 0,
        spacing: Number(bar.spacing ?? 4),
        colors,
        text: { font: base.font, size: base.size, weight: base.weight },
        left: modules(bar["modules-left"]),
        center: modules(bar["modules-center"]),
        right: modules(bar["modules-right"]),
      };
    });
    if (skipped.size > 0) console.error(`waybar parts left out: ${[...skipped].join(", ")}`);
    return { bars, skipped: [...skipped] };
  } catch (error) {
    console.error(`couldn't read ${file}: ${error instanceof Error ? error.message : error}`);
    return { bars: [], skipped: [] };
  }
}

const wants = ({ outputs }: WaybarBar, { name }: HyprciderMonitor) =>
  !outputs.includes(`!${name}`) && (outputs.length === 0 || outputs.includes(name) || outputs.includes("*") || outputs.every((output) => output.startsWith("!")));

export function WaybarBars({ waybar }: { waybar: Waybar }) {
  return (
    <>
      {waybar.bars.map(({ outputs, ...bar }, index) => (
        <HyprciderBar
          key={index}
          {...bar}
          // names from another computer would leave a display without a bar
          displays={(monitor) => wants(waybar.bars[index]!, monitor) || (index === 0 && !waybar.bars.some((one) => wants(one, monitor)))}
        />
      ))}
    </>
  );
}
