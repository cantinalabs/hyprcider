// the parts of the launcher and the cards that only work with values

import type { DisplaySnapshot } from "quickzsh";

// a sum typed into the launcher or null when it isnt one
export function calculate(text: string): number | null {
  const tokens = text.replace(/\s+/g, "").match(/\d+\.?\d*|\.\d+|[-+*/%^()]|./g);
  if (!tokens || !/\d/.test(text)) return null;
  let at = 0;
  let broken = false;
  const fail = () => {
    broken = true;
    return 0;
  };
  const value = (): number => {
    const token = tokens[at++];
    if (token === "(") {
      const inner = sum();
      return tokens[at++] === ")" ? inner : fail();
    }
    return token !== undefined && /^[\d.]+$/.test(token) ? Number(token) : fail();
  };
  const signed = (): number => {
    if (tokens[at] === "-") return at++, -signed();
    if (tokens[at] === "+") return at++, signed();
    const base = value();
    return tokens[at] === "^" ? (at++, base ** signed()) : base;
  };
  const product = (): number => {
    let left = signed();
    while (!broken && ["*", "/", "%"].includes(tokens[at]!)) {
      const sign = tokens[at++];
      const right = signed();
      left = sign === "*" ? left * right : sign === "/" ? left / right : left % right;
    }
    return left;
  };
  const sum = (): number => {
    let left = product();
    while (!broken && ["+", "-"].includes(tokens[at]!)) left = tokens[at++] === "+" ? left + product() : left - product();
    return left;
  };
  const result = sum();
  return broken || at < tokens.length || !Number.isFinite(result) ? null : Number(result.toPrecision(12));
}

// 5:30 and 1h30 and 25 are times and the rest is the name
export function parseTimer(text: string): { ms: number; label: string } | null {
  const [, first = "", rest = ""] = /^\s*(\S+)\s*(.*?)\s*$/.exec(text) ?? [];
  const clock = /^(\d{1,2}):(\d{1,2})(?::(\d{1,2}))?$/.exec(first);
  if (clock) {
    const [a, b, c] = clock.slice(1).map((n) => Number(n ?? Number.NaN)) as [number, number, number];
    const ms = (Number.isNaN(c) ? a * 60 + b : a * 3600 + b * 60 + c) * 1000;
    return ms > 0 ? { ms, label: rest } : null;
  }
  if (!/^\d+(?:\.\d+)?[hms]?(?:\d+(?:\.\d+)?[hms]?)*$/i.test(first)) return null;
  const units: Record<string, number> = { h: 3600, m: 60, s: 1 };
  let seconds = 0;
  let last = "";
  for (const [, amount, named] of first.toLowerCase().matchAll(/(\d+(?:\.\d+)?)([hms])?/g)) {
    last = named ?? (last === "m" ? "s" : "m");
    seconds += Number(amount) * units[last]!;
  }
  return seconds > 0 ? { ms: Math.round(seconds * 1000), label: rest } : null;
}

export function countdown(ms: number): string {
  const seconds = Math.max(0, Math.ceil(ms / 1000));
  const two = (n: number) => String(n).padStart(2, "0");
  const minutes = Math.floor(seconds / 60);
  return minutes >= 60 ? `${Math.floor(minutes / 60)}:${two(minutes % 60)}:${two(seconds % 60)}` : `${two(minutes)}:${two(seconds % 60)}`;
}

// how well a name fits what was typed and -1 when it doesnt
export function match(name: string, query: string): number {
  const [text, typed] = [name.toLowerCase(), query.toLowerCase().trim()];
  if (!typed) return 0;
  if (text === typed) return 100;
  if (text.startsWith(typed)) return 80;
  if (text.split(/[\s\-_.]+/).some((word) => word.startsWith(typed))) return 60;
  if (text.includes(typed)) return 40;
  let at = -1;
  for (const letter of typed) {
    at = text.indexOf(letter, at + 1);
    if (at < 0) return -1;
  }
  return 10;
}

// six weeks from monday with the days of other months marked
export function monthGrid(year: number, month: number): { date: Date; inside: boolean }[][] {
  const lead = (new Date(year, month, 1).getDay() + 6) % 7;
  const weeks = Math.ceil((lead + new Date(year, month + 1, 0).getDate()) / 7);
  return Array.from({ length: weeks }, (_, week) =>
    Array.from({ length: 7 }, (_, day) => {
      const date = new Date(year, month, 1 - lead + week * 7 + day);
      return { date, inside: date.getMonth() === month };
    }),
  );
}

export interface Area {
  x: number;
  y: number;
  width: number;
  height: number;
}
export interface Stage extends Area {
  bar: number; // the height of the bar at the top
  menu: boolean; // it lies on the menu bar
  notch: { width: number; middle: number } | null;
}

// where a display is counted from the top left like hyprcider does and quickzsh counts from the bottom
export function stages(displays: DisplaySnapshot[]): Stage[] {
  const main = displays.find((display) => display.x === 0 && display.y === 0) ?? displays[0];
  return displays.map((display) => {
    const menu = display.menuBarHeight >= 20; // smaller means it hides itself
    return {
      x: display.x,
      y: main!.y + main!.height - display.y - display.height,
      width: display.width,
      height: display.height,
      bar: display.hasNotch ? Math.max(display.notchHeight, menu ? display.menuBarHeight : 0) : menu ? display.menuBarHeight : 32,
      menu,
      notch: display.hasNotch ? { width: display.notchWidth, middle: display.notchCenterX } : null,
    };
  });
}
export const stageOf = (all: Stage[], { x, y, width, height }: Area) =>
  all.find((stage) => {
    const [across, down] = [x + width / 2, y + height / 2];
    return across >= stage.x && across < stage.x + stage.width && down >= stage.y && down < stage.y + stage.height;
  });

const SIGNS = {
  roman: ["I", "II", "III", "IV", "V", "VI", "VII", "VIII", "IX", "X"],
  kanji: ["一", "二", "三", "四", "五", "六", "七", "八", "九", "十"],
  greek: ["α", "β", "γ", "δ", "ε", "ζ", "η", "θ", "ι", "κ"],
};
export function workspaceSign(style: string, id: number, label: string): string {
  return SIGNS[style as keyof typeof SIGNS]?.[id - 1] ?? (label || String(id));
}

export const clockText = (date: Date, hours24: boolean, seconds = false) =>
  date.toLocaleTimeString("en-GB", { hour: "2-digit", minute: "2-digit", second: seconds ? "2-digit" : undefined, hour12: !hours24 }).toUpperCase();
