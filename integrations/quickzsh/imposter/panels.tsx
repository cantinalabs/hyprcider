/** @jsxImportSource quickzsh */
import { Box, Column, Icon, Image, Row, Spacer, Stack, useAppearance, useAudio, useBattery, useClock, useEffect, useHotkeys, useMemo, useNetwork, useState, type VNode } from "quickzsh";
import { useHyprcider, type HyprciderMonitor, type HyprciderWorkspace } from "../hyprcider/index";
import { Attention, CARD, CARD_WIDTH, Cover, Hours, Month, networkIcon, Progress, speakerIcon, Transport, useBrightness } from "./cards";
import { Launcher, LAUNCHER } from "./launcher";
import { BAR_STYLES, change, useSettings, WORKSPACE_STYLES } from "./settings";
import { close, show, type CardName, type PanelName } from "./state";
import { useStore } from "./store";
import { addTask, awake, bluetooth, findWallpapers, microphone, openPane, refreshBluetooth, refreshBrightness, refreshMicrophone, removeTask, SESSION, session, setBrightness, setVolume, setWallpaper, tasks, toggleAwake, toggleBluetooth, toggleDark, toggleMicrophone, toggleMute, toggleTask, toggleWifi, track, useThumb, wallpaper, weather, wifi } from "./system";
import { CELL, PADDING, PALETTES, useTheme } from "./theme";
import { useTyping } from "./typing";
import { Card, Level, List, Pill, Round, Rule, Say, tint, Typed } from "./ui";

const span = (cells: number, size: number) => cells * size + (cells - 1) * CELL.gutter;
const cols = (count: number) => span(count, CELL.width);
const rows = (count: number) => span(count, CELL.height);

function Tile({ icon, label, note, on, onClick, onMore }: { icon: string; label: string; note: string; on: boolean; onClick: () => void; onMore?: () => void }) {
  const t = useTheme();
  return (
    <Row width={CELL.width} height={CELL.height} paddingX={9} gap={8} align="center" radius={12} background={t.raised} borderColor={on ? t.accent : t.rim} borderWidth={1} hover={{ background: t.raisedHover }} press={{ scale: 0.97 }} onClick={onClick}>
      <Round icon={icon} size={30} glyph={13} active={on} color={t.muted} background={t.raisedHover} />
      <Column gap={2} flex={1}>
        <Say size={11} weight="semibold">{label}</Say>
        <Say size={10} color={on ? t.accent : t.muted}>{note}</Say>
      </Column>
      {onMore && (
        <Stack width={10} height={44} onClick={onMore}>
          <Icon name="chevron.right" size={9} color={t.muted} />
        </Stack>
      )}
    </Row>
  );
}

function Toggles({ monitor }: { monitor: string }) {
  const air = useStore(wifi);
  const blue = useStore(bluetooth);
  const input = useStore(microphone);
  const caffeine = useStore(awake);
  const { connected, interfaceType } = useNetwork();
  const { lowPowerMode } = useBattery();
  const { dark } = useAppearance();
  const more = (name: CardName) => () => show(name, monitor);
  return (
    <Column gap={CELL.gutter}>
      <Row gap={CELL.gutter}>
        <Tile icon={networkIcon(air.on, "wifi")} label="Wi-Fi" note={!air.on ? "Off" : air.name || (connected && interfaceType === "wifi" ? "Connected" : "On")} on={air.on} onClick={() => void toggleWifi()} onMore={more("network")} />
        <Tile icon="dot.radiowaves.left.and.right" label="Bluetooth" note={!blue.on ? "Off" : (blue.devices[0]?.name ?? "No devices")} on={blue.on} onClick={() => void toggleBluetooth()} onMore={more("bluetooth")} />
      </Row>
      <Row gap={CELL.gutter}>
        <Tile icon="gauge.with.dots.needle.50percent" label="Power" note={lowPowerMode ? "Low Power" : "Automatic"} on={lowPowerMode} onClick={() => openPane("com.apple.Battery-Settings.extension")} onMore={more("battery")} />
        <Tile icon={input > 0 ? "mic.fill" : "mic.slash.fill"} label="Mic" note={input > 0 ? "Live" : "Muted"} on={input > 0} onClick={toggleMicrophone} />
      </Row>
      <Row gap={CELL.gutter}>
        <Tile icon="cup.and.saucer.fill" label="Keep awake" note={caffeine ? "Awake" : "Off"} on={caffeine} onClick={toggleAwake} />
        <Tile icon="circle.lefthalf.filled" label="Dark mode" note={dark ? "Dark" : "Light"} on={dark} onClick={toggleDark} />
      </Row>
    </Column>
  );
}

function MediaBlock({ monitor }: { monitor: string }) {
  const now = useStore(track);
  return (
    <Card width={cols(2)} height={rows(2)} gap={8} onClick={() => show("media", monitor)}>
      <Row gap={12} align="center">
        <Cover src={now?.cover ?? ""} size={52} radius={8} />
        <Column gap={2} flex={1}>
          <Say size={13} weight="semibold">{now?.title ?? "Nothing playing"}</Say>
          <Say size={11} muted>{now?.artist ?? "Music and Spotify show here"}</Say>
        </Column>
      </Row>
      <Transport size={32} />
    </Card>
  );
}

function WeatherBlock({ monitor }: { monitor: string }) {
  const t = useTheme();
  const now = useStore(weather);
  return (
    <Card width={cols(2)} height={rows(2)} gap={10} onClick={() => show("weather", monitor)}>
      <Row gap={12} align="center" height={36}>
        <Icon name={now?.symbol ?? "cloud.fill"} size={24} color={t.ink} />
        <Say size={22} weight="semibold">{now ? `${now.temperature}°` : "--°"}</Say>
        <Column gap={1} flex={1}>
          <Say size={11} weight="medium">{now?.place ?? "Weather"}</Say>
          <Say size={10} muted>{now?.description ?? "No forecast"}</Say>
        </Column>
      </Row>
      <Hours count={5} />
    </Card>
  );
}

function Thumb({ path, width, height }: { path: string; width: number; height: number }) {
  const src = useThumb(path);
  return src ? <Image src={src} width={width} height={height} /> : null;
}

function Swatches({ size }: { size: number }) {
  const t = useTheme();
  return (
    <Row gap={6}>
      {[t.accent, t.accentHover, t.green, t.yellow, t.red].map((color, index) => <Box key={index} width={size} height={size} radius={size / 2} background={color} />)}
    </Row>
  );
}

function AppearanceBlock({ monitor }: { monitor: string }) {
  const t = useTheme();
  const wall = useStore(wallpaper);
  return (
    <Card width={cols(2)} height={rows(3)} padding={0} clip onClick={() => show("appearance", monitor)}>
      <Box width={cols(2)} height={rows(3) - 52} background={t.raisedHover} clip>
        <Thumb path={wall} width={cols(2)} height={rows(3) - 52} />
      </Box>
      <Row height={52} paddingX={14} align="center">
        <Say size={12} weight="semibold">{PALETTES.find((entry) => entry.id === t.id)!.name}</Say>
        <Spacer flex={1} />
        <Swatches size={12} />
      </Row>
    </Card>
  );
}

function TaskRow({ task, edit }: { task: { id: number; text: string; done: boolean }; edit?: boolean }) {
  const t = useTheme();
  return (
    <Row height={32} gap={10} paddingX={8} radius={8} align="center" background="#ffffff00" hover={{ background: t.raisedHover }} onClick={() => toggleTask(task.id)}>
      <Icon name={task.done ? "checkmark.circle.fill" : "circle"} size={14} color={task.done ? t.accent : t.muted} />
      <Say size={12} muted={task.done} flex={1}>{task.text}</Say>
      {edit && <Round icon="xmark" size={24} glyph={9} color={t.muted} onClick={() => removeTask(task.id)} />}
    </Row>
  );
}
const byDone = (all: { id: number; text: string; done: boolean }[]) => [...all].sort((a, b) => Number(a.done) - Number(b.done));

export function TaskList({ height, edit }: { height: number; edit?: boolean }) {
  return <List items={byDone(useStore(tasks))} rowHeight={32} height={height} empty="Nothing to do" row={(task) => <TaskRow key={task.id} task={task} edit={edit} />} />;
}

const DOORS: { name: PanelName; icon: string }[] = [
  { name: "stats", icon: "chart.bar.fill" },
  { name: "timer", icon: "timer" },
  { name: "tasks", icon: "checklist" },
  { name: "overview", icon: "square.grid.2x2.fill" },
  { name: "keys", icon: "keyboard" },
  { name: "appearance", icon: "gearshape.fill" },
];

function Centre({ monitor }: { monitor: string }) {
  const { volume, muted } = useAudio();
  const light = useBrightness();
  useEffect(() => {
    refreshBrightness();
    void refreshMicrophone();
    void refreshBluetooth();
  }, []);
  return (
    <Column gap={12}>
      <Row height={42} width={cols(6)} align="center">
        <Round icon="power" onClick={() => show("session", monitor)} />
        <Round icon="arrow.clockwise" onClick={() => show("session", monitor)} />
        <Spacer flex={1} />
        {DOORS.map((door) => <Round key={door.name} icon={door.icon} onClick={() => show(door.name, monitor)} />)}
      </Row>
      <Row gap={CELL.gutter} align="start">
        <Column gap={CELL.gutter}>
          <Toggles monitor={monitor} />
          <Stack width={cols(2)} height={rows(1)}>
            <Level icon={speakerIcon(volume, muted)} value={muted ? 0 : volume / 100} label={muted ? "Muted" : `${Math.round(volume)}%`} width={cols(2)} onChange={(next) => setVolume(next * 100)} onIcon={toggleMute} onMore={() => show("volume", monitor)} />
          </Stack>
          <Stack width={cols(2)} height={rows(1)}>
            {light >= 0 ? <Level icon="sun.max.fill" value={light} label={`${Math.round(light * 100)}%`} width={cols(2)} onChange={setBrightness} /> : <Say size={11} muted>This display has no brightness control</Say>}
          </Stack>
          <AppearanceBlock monitor={monitor} />
        </Column>
        <Column gap={CELL.gutter}>
          <MediaBlock monitor={monitor} />
          <WeatherBlock monitor={monitor} />
          <Card width={cols(2)} height={rows(4)} onClick={() => show("calendar", monitor)}>
            <Month width={cols(2) - 28} row={34} />
          </Card>
        </Column>
        <Column gap={CELL.gutter}>
          <Card width={cols(2)} height={rows(4)} gap={8}>
            <Say size={13} weight="semibold">Notifications</Say>
            <Attention height={rows(4) - 54} />
          </Card>
          <Card width={cols(2)} height={rows(4)} gap={8}>
            <Row height={18} align="center">
              <Say size={13} weight="semibold">Tasks</Say>
              <Spacer flex={1} />
              <Round icon="plus" size={24} glyph={10} onClick={() => show("tasks", monitor)} />
            </Row>
            <TaskList height={rows(4) - 54} />
          </Card>
        </Column>
      </Row>
    </Column>
  );
}
const CENTRE = { width: cols(6) + 2 * PADDING, height: 42 + 12 + rows(8) + 2 * PADDING };

// overview

const OVERVIEW_GAP = 10;
function overviewSize(area: { width: number; height: number }, count: number) {
  const width = Math.min(1560, area.width - 40);
  const cell = Math.floor((width - 2 * PADDING - 4 * OVERVIEW_GAP) / 5);
  const tall = Math.round((cell * area.height) / area.width);
  const lines = Math.max(1, Math.ceil(count / 5));
  return { cell, tall, lines, width, height: 2 * PADDING + lines * tall + (lines - 1) * OVERVIEW_GAP };
}

// the workspaces of a display and the empty ones up to the count that always shows
export function workspacesFor(workspaces: HyprciderWorkspace[], monitor: string, count: number) {
  const own = workspaces.filter((entry) => entry.monitor === monitor && !entry.special);
  const elsewhere = new Set(workspaces.filter((entry) => entry.monitor !== monitor && (entry.visible || entry.windows.length)).map((entry) => entry.id));
  const ids = new Set(own.map((entry) => entry.id));
  for (let id = 1; id <= count; id++) if (!elsewhere.has(id)) ids.add(id);
  return [...ids]
    .filter((id) => id > 0)
    .sort((a, b) => a - b)
    .map((id) => {
      const entry = own.find((other) => other.id === id);
      return { id, name: entry?.name ?? String(id), label: entry?.label ?? String(id), visible: entry?.visible ?? false, urgent: entry?.urgent ?? false, windows: entry?.windows ?? [] };
    });
}

function Overview({ monitor }: { monitor: string }) {
  const t = useTheme();
  const small = useThumb(useStore(wallpaper));
  const { workspaceCount } = useSettings();
  const { workspaces, monitors, dispatch } = useHyprcider();
  const area = monitors.find((entry) => entry.name === monitor)?.workArea;
  const shown = workspacesFor(workspaces, monitor, workspaceCount);
  const [at, setAt] = useState(() => Math.max(0, shown.findIndex((entry) => entry.visible)));
  const go = (name: string) => {
    close();
    void dispatch("workspace", name);
  };
  const step = (by: number) => setAt((at + by + shown.length) % shown.length);
  useHotkeys({ left: () => step(-1), right: () => step(1), up: () => step(-5), down: () => step(5), return: () => shown[at] && go(shown[at]!.name), escape: close });
  if (!area) return null;
  const { cell, tall, lines } = overviewSize(area, shown.length);
  const scale = cell / area.width;
  return (
    <Column gap={OVERVIEW_GAP}>
      {Array.from({ length: lines }, (_, line) => (
        <Row key={line} gap={OVERVIEW_GAP}>
          {shown.slice(line * 5, line * 5 + 5).map((entry, index) => {
            const lit = entry.visible || line * 5 + index === at;
            return (
              <Box key={entry.id} width={cell} height={tall} radius={12} background="#000000" borderColor={lit ? t.accent : t.rim} borderWidth={line * 5 + index === at ? 2 : 1} clip onClick={() => go(entry.name)}>
                {/* the picture can load late and new things go on top so it gets a box below the windows */}
                <Box key="picture" position="absolute" x={0} y={0} width={cell} height={tall}>
                  {small && <Image width={cell} height={tall} src={small} opacity={entry.windows.length ? 0.3 : 0.62} />}
                </Box>
                {!entry.windows.length && <Stack position="absolute" x={0} y={0} width={cell} height={tall}><Say size={30} weight="semibold" color="#ffffffcc">{entry.label}</Say></Stack>}
                {entry.windows.map((window) => {
                  const [w, h] = [Math.max(8, window.width * scale), Math.max(8, window.height * scale)];
                  return (
                    <Column
                      key={window.id}
                      position="absolute"
                      x={(window.x - area.x) * scale}
                      y={(window.y - area.y) * scale}
                      width={w}
                      height={h}
                      radius={6}
                      gap={4}
                      padding={6}
                      align="center"
                      justify="center"
                      background={tint(t.raised, 0.94)}
                      borderColor={window.focused ? t.accent : t.rim}
                      borderWidth={1}
                      clip
                      hover={{ background: t.raisedHover }}
                      onClick={() => {
                        close();
                        void dispatch("focuswindow", `address:0x${window.id.toString(16)}`);
                      }}
                    >
                      <Say size={Math.min(12, Math.max(8, w / 10))} weight="semibold" maxWidth={w - 10}>{window.app}</Say>
                      {h > 44 && <Say size={9} muted maxWidth={w - 10}>{window.title}</Say>}
                    </Column>
                  );
                })}
              </Box>
            );
          })}
        </Row>
      ))}
    </Column>
  );
}

// session

function Session() {
  const t = useTheme();
  const [at, setAt] = useState(0);
  const [armed, arm] = useState("");
  useEffect(() => {
    if (!armed) return;
    const timeout = setTimeout(() => arm(""), 3000);
    return () => clearTimeout(timeout);
  }, [armed]);
  const activate = (action: (typeof SESSION)[number]) => {
    if (action.destructive && armed !== action.id) return arm(action.id);
    close();
    session(action.id);
  };
  const step = (by: number) => {
    setAt((at + by + SESSION.length) % SESSION.length);
    arm("");
  };
  useHotkeys({ left: () => step(-1), right: () => step(1), tab: () => step(1), return: () => activate(SESSION[at]!), escape: close });
  return (
    <Row gap={12}>
      {SESSION.map((action, index) => {
        const [picked, hot] = [index === at, armed === action.id];
        const ink = hot ? t.accentText : picked ? t.accent : t.ink;
        return (
          <Column key={action.id} width={126} height={140} gap={10} align="center" justify="center" radius={12} background={hot ? t.red : picked ? t.raisedHover : t.raised} borderColor={hot ? t.red : picked ? t.accent : t.rim} borderWidth={picked || hot ? 2 : 1} onHoverStart={() => index !== at && setAt(index)} onClick={() => activate(action)}>
            <Icon name={action.icon} size={28} color={ink} />
            <Say size={11} weight={picked ? "semibold" : "regular"} color={hot ? t.accentText : t.muted}>{hot ? "Confirm" : action.label}</Say>
          </Column>
        );
      })}
    </Row>
  );
}

// appearance

const Line = ({ label, children }: { label: string; children: VNode | VNode[] }) => (
  <Row height={30} gap={8} align="center">
    <Say size={11} muted width={92}>{label}</Say>
    {children}
  </Row>
);

function Appearance() {
  const t = useTheme();
  const settings = useSettings();
  const wall = useStore(wallpaper);
  const pictures = useMemo(() => findWallpapers(settings.wallpapers), [settings.wallpapers]);
  const [page, turn] = useState(0);
  const pages = Math.max(1, Math.ceil(pictures.length / 6));
  useHotkeys({ left: () => turn(Math.max(0, page - 1)), right: () => turn(Math.min(pages - 1, page + 1)), escape: close });
  return (
    <Column gap={14} align="stretch">
      <Row height={26} align="center">
        <Say size={16} weight="semibold">Appearance</Say>
        <Spacer flex={1} />
        <Say size={11} muted>{pictures.length ? `${page + 1} of ${pages}` : `No pictures in ${settings.wallpapers}`}</Say>
        {pages > 1 && <Round icon="chevron.left" size={26} glyph={10} onClick={() => turn(Math.max(0, page - 1))} />}
        {pages > 1 && <Round icon="chevron.right" size={26} glyph={10} onClick={() => turn(Math.min(pages - 1, page + 1))} />}
      </Row>
      <Row gap={10} height={88}>
        {pictures.slice(page * 6, page * 6 + 6).map((path) => (
          <Box key={path} width={141} height={88} radius={12} background={t.raised} borderColor={path === wall ? t.accent : t.rim} borderWidth={path === wall ? 2 : 1} clip hover={{ opacity: 0.85 }} onClick={() => void setWallpaper(path)}>
            <Thumb path={path} width={141} height={88} />
          </Box>
        ))}
      </Row>
      <Row gap={10}>
        {PALETTES.map((entry) => {
          const colors = entry.id === "adaptive" && t.id === "adaptive" ? t : entry.colors;
          return (
            <Column key={entry.id} width={80.5} height={62} gap={7} align="center" justify="center" radius={12} background={entry.id === "adaptive" ? t.raised : colors.background} borderColor={entry.id === t.id ? t.accent : t.rim} borderWidth={entry.id === t.id ? 2 : 1} onClick={() => change({ palette: entry.id })}>
              <Row gap={4}>{[colors.accent, colors.green, colors.red].map((color, index) => <Box key={index} width={12} height={12} radius={6} background={color} />)}</Row>
              <Say size={9} maxWidth={72} color={entry.id === "adaptive" ? t.ink : colors.text}>{entry.name.replace("Catppuccin ", "")}</Say>
            </Column>
          );
        })}
      </Row>
      <Rule />
      <Line label="Bar">{BAR_STYLES.map((style) => <Pill key={style} label={style === "island" ? "One island" : "Grouped"} active={settings.barStyle === style} onClick={() => change({ barStyle: style })} />)}</Line>
      <Line label="Workspaces">{WORKSPACE_STYLES.map((style) => <Pill key={style} label={style[0]!.toUpperCase() + style.slice(1)} active={settings.workspaceStyle === style} onClick={() => change({ workspaceStyle: style })} />)}</Line>
      <Line label="Island">
        <Pill label="Floating" active={!settings.islandAttached} onClick={() => change({ islandAttached: false })} />
        <Pill label="Attached" active={settings.islandAttached} onClick={() => change({ islandAttached: true })} />
      </Line>
      <Line label="Widgets">
        <Pill label="Classic" active={settings.surface === "classic"} onClick={() => change({ surface: "classic" })} />
        <Pill label="Glass" active={settings.surface === "glass"} onClick={() => change({ surface: "glass" })} />
      </Line>
    </Column>
  );
}

// tasks

function Tasks() {
  const t = useTheme();
  const [text, setText] = useState("");
  const add = () => {
    if (text.trim()) addTask(text.trim());
    setText("");
  };
  useTyping(text, setText, { return: add, escape: close });
  return (
    <Column gap={10} align="stretch">
      <Say size={16} weight="semibold">Tasks</Say>
      <Row height={38} gap={10} paddingX={12} align="center" radius={12} background={t.raised} borderColor={t.rim} borderWidth={1}>
        <Icon name="plus" size={12} color={t.accent} />
        <Typed text={text} hint="Type a task and press return" size={13} />
      </Row>
      <TaskList height={270} edit />
    </Column>
  );
}

// keys

interface Bind {
  modmask: number;
  key: string;
  dispatcher: string;
  arg: string;
  description?: string;
}
const MODS: [number, string][] = [[4, "⌃"], [8, "⌥"], [1, "⇧"], [64, "⌘"]];
export const chord = (bind: Bind) => MODS.filter(([bit]) => bind.modmask & bit).map(([, sign]) => sign).join("") + (bind.key.length === 1 ? bind.key.toUpperCase() : bind.key);

function Keys() {
  const t = useTheme();
  const { request } = useHyprcider();
  const [binds, setBinds] = useState<Bind[] | null>(null);
  useEffect(() => {
    void Promise.resolve(request("j/binds"))
      .then((text) => setBinds(JSON.parse(String(text))))
      .catch(() => setBinds([]));
  }, []);
  useHotkeys({ escape: close });
  const pairs = Array.from({ length: Math.ceil((binds?.length ?? 0) / 2) }, (_, index) => binds!.slice(index * 2, index * 2 + 2));
  return (
    <Column gap={12} align="stretch">
      <Say size={16} weight="semibold">Keys</Say>
      <List
        items={pairs}
        rowHeight={30}
        height={400}
        empty={binds ? "Hyprcider isn't running" : ""}
        row={(pair, index) => (
          <Row key={index} height={30} gap={20}>
            {pair.map((bind, side) => (
              <Row key={side} width={390} height={30} gap={12} align="center">
                <Box height={22} paddingX={8} radius={6} background={t.raised} borderColor={t.rim} borderWidth={1} align="center" justify="center">
                  <Say size={11} weight="semibold">{chord(bind)}</Say>
                </Box>
                <Say size={11} muted flex={1}>{bind.description || `${bind.dispatcher} ${bind.arg}`.trim()}</Say>
              </Row>
            ))}
          </Row>
        )}
      />
    </Column>
  );
}

const Closing = ({ children }: { children?: VNode | null }) => {
  useHotkeys({ escape: close });
  return children ?? null;
};

// what a panel shows and the room it takes
export function panelFor(name: PanelName, monitor: HyprciderMonitor, workspaceTotal: number): { width: number; height: number; view: VNode } {
  if (name in CARD) {
    const { height, view: View } = CARD[name as CardName];
    return { width: CARD_WIDTH, height: name === "media" && !track.get() ? 84 : height, view: <Closing><View /></Closing> };
  }
  const at = monitor.name;
  switch (name) {
    case "launcher":
      return { ...LAUNCHER, view: <Launcher monitor={at} /> };
    case "overview": {
      const { width, height } = overviewSize(monitor.workArea, workspaceTotal);
      return { width, height, view: <Overview monitor={at} /> };
    }
    case "session":
      return { width: 5 * 126 + 4 * 12 + 2 * PADDING, height: 180, view: <Session /> };
    case "appearance":
      return { width: 940, height: 438, view: <Appearance /> };
    case "tasks":
      return { width: 460, height: 388, view: <Tasks /> };
    case "keys":
      return { width: 840, height: 472, view: <Keys /> };
    default:
      return { ...CENTRE, view: <Closing><Centre monitor={at} /></Closing> };
  }
}
