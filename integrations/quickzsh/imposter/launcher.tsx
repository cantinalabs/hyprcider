/** @jsxImportSource quickzsh */
import { Box, Column, Icon, Image, Row, useEffect, useMemo, useState } from "quickzsh";
import { useHyprcider } from "../hyprcider/index";
import { calculate, countdown, match, parseTimer } from "./logic";
import { close, show, type PanelName } from "./state";
import { useStore } from "./store";
import { findApps, launch, launches, startTimer } from "./system";
import { useTheme } from "./theme";
import { useTyping } from "./typing";
import { List, Rule, Say, Typed } from "./ui";

interface Result {
  key: string;
  title: string;
  note: string;
  icon?: string;
  image?: string;
  act: () => void;
}

const DOORS: { name: PanelName; title: string; note: string; icon: string }[] = [
  { name: "centre", title: "Control centre", note: "Switches, sound and light", icon: "switch.2" },
  { name: "overview", title: "Workspace overview", note: "Every workspace side by side", icon: "square.grid.2x2.fill" },
  { name: "appearance", title: "Appearance", note: "The wallpaper and the palette", icon: "paintpalette.fill" },
  { name: "tasks", title: "Tasks", note: "What is left to do", icon: "checklist" },
  { name: "stats", title: "System statistics", note: "Processor, memory and disk", icon: "chart.bar.fill" },
  { name: "calendar", title: "Calendar", note: "The month", icon: "calendar" },
  { name: "session", title: "Session menu", note: "Lock, suspend, log out, restart, off", icon: "power" },
  { name: "keys", title: "Keys", note: "Every shortcut on one sheet", icon: "keyboard" },
];

export const LAUNCHER = { width: 560, height: 520 };
const HEIGHT = LAUNCHER.height - 40 - 57;

export function Launcher({ monitor }: { monitor: string }) {
  const t = useTheme();
  const { windows, dispatch } = useHyprcider();
  const used = useStore(launches);
  const apps = useMemo(findApps, []);
  const [text, setText] = useState("");
  const [at, setAt] = useState(0);

  const results = useMemo<Result[]>(() => {
    const rank = <T,>(items: T[], name: (item: T) => string, query: string, weight: (item: T) => number = () => 0) =>
      items
        .map((item) => ({ item, score: match(name(item), query), weight: weight(item) }))
        .filter(({ score }) => score >= 0)
        .sort((a, b) => b.score - a.score || b.weight - a.weight)
        .map(({ item }) => item);
    const query = text.slice(1);
    if (text.startsWith("@")) {
      return rank(windows, (window) => `${window.title} ${window.app}`, query, (window) => -window.recent).map((window) => ({
        key: `w${window.id}`,
        title: window.title || window.app,
        note: window.app,
        icon: "macwindow",
        act: () => void dispatch("focuswindow", `address:0x${window.id.toString(16)}`),
      }));
    }
    if (text.startsWith(">")) {
      return rank(DOORS, (door) => door.title, query).map((door) => ({ key: door.name, title: door.title, note: door.note, icon: door.icon, act: () => show(door.name, monitor) }));
    }
    if (text.startsWith("!")) {
      const found = parseTimer(query);
      if (!found) return [{ key: "hint", title: "Start a timer", note: "Such as 5:30, 1h30 or 25 tea", icon: "timer", act: () => {} }];
      return [{ key: "timer", title: `Start ${countdown(found.ms)}`, note: found.label || "Timer", icon: "timer", act: () => startTimer(found.ms, found.label) }];
    }
    const sum = calculate(text.replace(/^=/, ""));
    const plainNumber = /^\s*[\d.]+\s*$/.test(text);
    const answer: Result[] = sum !== null && !plainNumber ? [{ key: "sum", title: String(sum), note: "Copy the answer", icon: "equal", act: () => void copy(String(sum)) }] : [];
    if (text.startsWith("=")) return answer;
    return [
      ...answer,
      ...rank(apps, (app) => app.name, text, (app) => used[app.path] ?? 0).map((app) => ({
        key: app.path,
        title: app.name,
        note: app.path.replace(/\/[^/]+$/, ""),
        image: app.path,
        act: () => launch(app.path),
      })),
    ];
  }, [text, windows, used]);

  useEffect(() => setAt(0), [text]);
  const chosen = Math.min(at, Math.max(0, results.length - 1));
  const choose = (result?: Result) => {
    if (!result || result.key === "hint") return;
    close();
    result.act();
  };
  const step = (by: number) => setAt(results.length ? (chosen + by + results.length) % results.length : 0);
  useTyping(text, setText, {
    return: () => choose(results[chosen]),
    escape: close,
    up: () => step(-1),
    down: () => step(1),
    tab: () => step(1),
    "shift+tab": () => step(-1),
  });

  // the window of rows follows the chosen one
  const rows = Math.floor((HEIGHT + 2) / 50);
  const first = Math.max(0, Math.min(chosen - rows + 2, results.length - rows));
  const mode = { "=": "equal", "@": "macwindow", ">": "square.grid.3x3.fill", "!": "timer" }[text[0] ?? ""] ?? "square.grid.3x3.fill";

  return (
    <Column gap={8} align="stretch">
      <Row height={40} gap={12} paddingX={8} align="center">
        <Icon name={mode} size={14} color={t.accent} />
        <Typed text={text} hint="Search…" size={16} />
      </Row>
      <Rule />
      <List
        key={first}
        items={results.slice(first)}
        rowHeight={48}
        height={HEIGHT}
        empty="Nothing found"
        row={(result, index) => {
          const active = first + index === chosen;
          return (
            <Row key={result.key} height={48} gap={12} paddingX={10} align="center" radius={8} background={active ? t.raisedHover : "#ffffff00"} hover={{ background: t.raisedHover }} onClick={() => choose(result)}>
              {result.image ? <Image src={result.image} width={28} height={28} /> : <Box width={28} height={28} align="center" justify="center"><Icon name={result.icon!} size={16} color={t.accent} /></Box>}
              <Column gap={2} flex={1}>
                <Say size={13} weight="medium">{result.title}</Say>
                <Say size={10} muted>{result.note}</Say>
              </Column>
            </Row>
          );
        }}
      />
    </Column>
  );
}

async function copy(text: string) {
  const child = Bun.spawn(["pbcopy"], { stdin: "pipe" });
  child.stdin.write(text);
  await child.stdin.end();
}
