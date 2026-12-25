// waybars format strings

export type Value = string | number | Date | undefined;

const two = (n: number) => String(n).padStart(2, "0");
const words = (date: Date, options: Intl.DateTimeFormatOptions) => date.toLocaleDateString("en-US", options);
const twelve = (date: Date) => date.getHours() % 12 || 12;
const dayOfYear = (date: Date) =>
  Math.round((Date.UTC(date.getFullYear(), date.getMonth(), date.getDate()) - Date.UTC(date.getFullYear(), 0, 1)) / 864e5) + 1;

function isoWeek(date: Date): number {
  const thursday = new Date(date.getFullYear(), date.getMonth(), date.getDate() + 4 - (date.getDay() || 7));
  return Math.ceil(dayOfYear(thursday) / 7);
}

const TIME: Record<string, (date: Date) => string> = {
  a: (d) => words(d, { weekday: "short" }),
  A: (d) => words(d, { weekday: "long" }),
  b: (d) => words(d, { month: "short" }),
  h: (d) => words(d, { month: "short" }),
  B: (d) => words(d, { month: "long" }),
  c: (d) => time(d, "%a %b %e %H:%M:%S %Y"),
  d: (d) => two(d.getDate()),
  D: (d) => time(d, "%m/%d/%y"),
  e: (d) => String(d.getDate()).padStart(2),
  F: (d) => time(d, "%Y-%m-%d"),
  H: (d) => two(d.getHours()),
  I: (d) => two(twelve(d)),
  j: (d) => String(dayOfYear(d)).padStart(3, "0"),
  k: (d) => String(d.getHours()).padStart(2),
  l: (d) => String(twelve(d)).padStart(2),
  m: (d) => two(d.getMonth() + 1),
  M: (d) => two(d.getMinutes()),
  n: () => "\n",
  p: (d) => (d.getHours() < 12 ? "AM" : "PM"),
  P: (d) => (d.getHours() < 12 ? "am" : "pm"),
  r: (d) => time(d, "%I:%M:%S %p"),
  R: (d) => time(d, "%H:%M"),
  S: (d) => two(d.getSeconds()),
  T: (d) => time(d, "%H:%M:%S"),
  u: (d) => String(d.getDay() || 7),
  V: (d) => two(isoWeek(d)),
  w: (d) => String(d.getDay()),
  x: (d) => time(d, "%m/%d/%y"),
  X: (d) => time(d, "%H:%M:%S"),
  y: (d) => two(d.getFullYear() % 100),
  Y: (d) => String(d.getFullYear()),
  Z: (d) => d.toLocaleTimeString("en-US", { timeZoneName: "short" }).split(" ").at(-1)!,
  "%": () => "%",
};

export function time(date: Date, format: string): string {
  return format.replace(/%([-_EO]?)([a-zA-Z%])/g, (all, flag: string, letter: string) => {
    const text = TIME[letter]?.(date);
    return text === undefined ? all : flag === "-" ? text.replace(/^[0 ]+(?=\d)/, "") : text;
  });
}

function show(value: Value, spec: string): string {
  if (value === undefined) return "";
  if (value instanceof Date) return time(value, spec.replace(/^L/, "") || "%H:%M");
  const [, side = "", width = "", digits] = /^0?([<>^]?)(\d*)(?:\.(\d+))?/.exec(spec) ?? [];
  let text = String(value);
  if (typeof value === "number") text = digits !== undefined ? value.toFixed(Number(digits)) : String(Math.round(value * 10) / 10);
  const missing = Math.max(0, Number(width) - text.length);
  if (side === "<") return text + " ".repeat(missing);
  if (side === "^") return " ".repeat(missing >> 1) + text + " ".repeat(missing - (missing >> 1));
  return typeof value === "number" || side === ">" ? " ".repeat(missing) + text : text + " ".repeat(missing);
}

const ENTITIES: Record<string, string> = { amp: "&", lt: "<", gt: ">", quot: '"', apos: "'", nbsp: "\u00a0" };

// colours and fonts inside a format are left out
export const withoutMarkup = (text: string) =>
  text
    .replace(/<\/?[a-z][^<>]*>/gi, "")
    .replace(/&(?:#(\d+)|#x([\da-f]+)|(\w+));/gi, (all, dec, hex, name) =>
      dec ? String.fromCodePoint(Number(dec)) : hex ? String.fromCodePoint(Number.parseInt(hex, 16)) : (ENTITIES[name] ?? all),
    );

// an unnamed place takes the value called first
export function fill(format: string, values: Record<string, Value>): string {
  return withoutMarkup(format)
    .replace(/\{\{|\}\}|\{([^{}:]*)(?::([^{}]*))?\}/g, (all, name: string | undefined, spec = "") => {
      if (all === "{{") return "{";
      if (all === "}}") return "}";
      return show(values[!name || name === "0" ? "first" : name], spec);
    })
    .trim();
}

export type Icons = string | string[] | Record<string, string | string[]>;

// the icon for how full something is or for the first name thats there
export function pick(icons: Icons | undefined, percent: number, ...names: string[]): string {
  if (icons === undefined) return "";
  if (typeof icons === "string") return icons;
  if (Array.isArray(icons)) return icons[Math.min(icons.length - 1, Math.max(0, Math.floor((percent / 100) * icons.length)))] ?? "";
  for (const name of [...names, "default"]) if (icons[name] !== undefined) return pick(icons[name], percent);
  return "";
}
