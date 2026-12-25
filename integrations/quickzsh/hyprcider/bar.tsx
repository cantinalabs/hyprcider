/** @jsxImportSource quickzsh */
import {
  Box,
  Icon,
  Row,
  Stack,
  Surface,
  Text,
  useAudio,
  useBattery,
  useClock,
  useDisk,
  useEffect,
  useNetwork,
  useRef,
  useState,
  useSystemStats,
  type Child,
  type ComponentFn,
  type FontWeight,
} from "quickzsh";
import type { HyprciderMonitor, HyprciderState, HyprciderWindow, HyprciderWorkspace } from "./connector";
import { fill, pick, type Icons, type Value } from "./format";
import { useHyprcider, useReservedEdges, type Hyprcider } from "./hooks";

export interface HyprciderBarColors {
  bar: string;
  text: string;
  mutedText: string;
  hover: string;
  warning: string;
  accent: string;
  accentText: string;
}

export interface ModuleStyle {
  color?: string;
  background?: string;
  radius?: number;
  paddingX?: number;
  font?: string;
  size?: number;
  weight?: FontWeight;
}

export type ModuleName =
  | "workspaces"
  | "scratchpad"
  | "layout"
  | "submap"
  | "window"
  | "cpu"
  | "memory"
  | "disk"
  | "network"
  | "volume"
  | "battery"
  | "clock"
  | "overview"
  | "search"
  | "shortcuts"
  | "text";

export interface ModuleOptions {
  type: ModuleName;
  format?: string; // as in waybar and without one it has an icon
  formats?: Record<string, string>; // by state such as charging or muted
  icons?: Icons;
  states?: Record<string, number>; // names for levels
  style?: ModuleStyle;
  styles?: Record<string, ModuleStyle>; // by state or for workspaces active urgent visible and empty
  maxLength?: number;
  persistent?: number[]; // workspaces that always show
  everyDisplay?: boolean; // show the workspaces of all displays
  onClick?: () => void;
}

// a component of your own gets the display its on
export type Module = ModuleName | ModuleOptions | ComponentFn<{ monitor?: HyprciderMonitor }>;

interface ModuleProps {
  options: ModuleOptions;
  colors: HyprciderBarColors;
  base: ModuleStyle;
  height: number;
  monitor?: HyprciderMonitor;
  hypr: Hyprcider;
}

const opaque = (color: string) => color.slice(0, 7);

function readableOn(color: string): string {
  const [r = 0, g = 0, b = 0] = [1, 3, 5].map((at) => Number.parseInt(color.slice(at, at + 2), 16));
  return r * 0.299 + g * 0.587 + b * 0.114 > 140 ? "#14161b" : "#ffffff";
}

// what isnt set follows hyprciders borders
export function barColors(state: Pick<HyprciderState, "colors">, custom: Partial<HyprciderBarColors> = {}): HyprciderBarColors {
  const accent = custom.accent ?? opaque(state.colors.active[0] ?? "#33ccff");
  return {
    bar: "#14161bf0",
    text: "#eef0f4",
    mutedText: "#9ba3b0",
    hover: "#ffffff1a",
    warning: "#ff8f7d",
    accentText: accent.startsWith("#") ? readableOn(accent) : "#ffffff",
    ...Object.fromEntries(Object.entries(custom).filter(([, color]) => color)),
    accent,
  };
}

const shorten = (text: string, length?: number) => (length && text.length > length ? `${text.slice(0, length - 1).trimEnd()}…` : text);

function Label({
  props: { options, colors, base, height },
  icon,
  text,
  state,
  warning,
  maxWidth,
  onClick,
  onScroll,
}: {
  props: ModuleProps;
  icon?: string;
  text?: string;
  state?: string;
  warning?: boolean;
  maxWidth?: number;
  onClick?: () => void;
  onScroll?: (deltaY: number) => void;
}) {
  const style = { ...base, ...options.style, ...(state ? options.styles?.[state] : undefined) };
  const color = style.color ?? (warning ? colors.warning : colors.text);
  const click = options.onClick ?? onClick;
  if (!text && !icon) return null;
  return (
    <Row
      height={height - 6}
      align="center"
      gap={5}
      paddingX={style.paddingX ?? 7}
      radius={style.radius ?? 6}
      background={style.background ?? "clear"}
      hover={click ? { background: colors.hover } : undefined}
      onClick={click}
      onScroll={onScroll}
    >
      {icon && <Icon name={icon} size={(style.size ?? 12) + 0.5} weight="medium" color={color} />}
      {text && (
        <Text size={style.size ?? 12} weight={style.weight ?? "medium"} font={style.font} color={color} maxLines={1} maxWidth={maxWidth} tabular>
          {shorten(text, options.maxLength)}
        </Text>
      )}
    </Row>
  );
}

// the lowest level its under or the highest its over
function levelOf(states: Record<string, number> | undefined, value: number, low: boolean): string | undefined {
  const reached = Object.entries(states ?? {}).filter(([, level]) => (low ? value <= level : value >= level));
  return reached.sort((a, b) => (low ? a[1] - b[1] : b[1] - a[1]))[0]?.[0];
}

function formatted({ format, formats = {} }: ModuleOptions, values: Record<string, Value>, ...states: (string | undefined)[]) {
  for (const state of states) if (state && formats[state] !== undefined) return fill(formats[state], values);
  return format === undefined ? undefined : fill(format, values);
}

function Workspaces(props: ModuleProps) {
  const { options, colors, base, height, monitor, hypr } = props;
  const mine = (on: string) => options.everyDisplay || !monitor || on === monitor.name;
  const shown = hypr.workspaces.filter((workspace) => !workspace.special && mine(workspace.monitor));
  const missing = (options.persistent ?? []).filter((id) => !hypr.workspaces.some((workspace) => workspace.id === id));
  const empty = missing.map((id): HyprciderWorkspace => ({
    id,
    name: String(id),
    label: String(id),
    monitor: monitor?.name ?? "",
    layout: "",
    special: false,
    focused: false,
    visible: false,
    urgent: false,
    windows: [],
  }));
  const all = [...shown, ...empty].sort((a, b) => Number(a.id < 0) - Number(b.id < 0) || Math.abs(a.id) - Math.abs(b.id));
  const here = all.findIndex((workspace) => workspace.id === monitor?.workspace);
  const lastScroll = useRef(0);
  const scroll = (deltaY: number) => {
    if (!deltaY || Date.now() - lastScroll.current < 240) return;
    lastScroll.current = Date.now();
    const next = all[here + (deltaY > 0 ? -1 : 1)];
    if (next) hypr.dispatch("workspace", next.name);
  };
  return (
    <Row
      height={height - 6}
      align="center"
      gap={2}
      paddingX={options.style?.paddingX ?? 0}
      radius={options.style?.radius ?? 6}
      background={options.style?.background ?? "clear"}
      onScroll={scroll}
    >
      {all.map((workspace) => {
        const active = monitor ? workspace.id === monitor.workspace : workspace.focused;
        const states = [active && "active", workspace.urgent && "urgent", workspace.windows.length === 0 && "empty"].filter((state) => state !== false);
        const own = { ...base, ...options.style, ...options.styles?.normal };
        for (const state of [...states].reverse()) Object.assign(own, options.styles?.[state]);
        const icon = pick(options.icons, 0, ...(workspace.urgent ? ["urgent"] : []), ...(active ? ["active"] : []), workspace.label, ...(workspace.visible ? ["visible"] : []), ...states);
        const text =
          options.format === undefined
            ? workspace.label
            : fill(options.format, { first: workspace.label, name: workspace.label, id: workspace.id, icon: icon || workspace.label, windows: "" });
        // the display with the focus stands out from the others
        const styled = options.styles?.active !== undefined;
        const background = own.background !== undefined && (styled || !active) ? own.background : active ? (monitor?.focused === false ? colors.hover : colors.accent) : "clear";
        const color = active && !styled ? (monitor?.focused === false ? colors.text : colors.accentText) : workspace.urgent && !options.styles?.urgent ? colors.warning : (own.color ?? (workspace.windows.length > 0 ? colors.text : colors.mutedText));
        return (
          <Row
            key={workspace.name}
            height={height - 8}
            minWidth={height - 6}
            align="center"
            justify="center"
            paddingX={own.paddingX ?? 7}
            radius={options.styles?.normal?.radius ?? 6}
            background={background}
            hover={active ? undefined : { background: colors.hover }}
            onClick={() => hypr.dispatch("workspace", workspace.name)}
          >
            <Text size={own.size ?? 12} weight={active ? "semibold" : "medium"} font={own.font} color={color} tabular>
              {text}
            </Text>
            {workspace.urgent && !active && !options.styles?.urgent && (
              <Box position="absolute" top={2} right={-5} width={5} height={5} radius={2.5} background={colors.warning} />
            )}
          </Row>
        );
      })}
    </Row>
  );
}

function Scratchpad(props: ModuleProps) {
  const { hypr, monitor, colors } = props;
  const pads = hypr.workspaces.filter((workspace) => workspace.special && workspace.windows.length > 0);
  const count = pads.reduce((sum, pad) => sum + pad.windows.length, 0);
  if (count === 0) return null;
  const pad = pads.find((one) => one.id === monitor?.special) ?? pads[0]!;
  const open = pads.some((one) => one.visible);
  const values = { first: count, count, icon: pick(props.options.icons, 0, open ? "open" : "closed") };
  const text = formatted(props.options, values);
  return (
    <Label
      props={open ? { ...props, base: { ...props.base, color: colors.accent } } : props}
      icon={text === undefined ? "tray.full" : undefined}
      text={text ?? String(count)}
      onClick={() => hypr.dispatch("togglespecialworkspace", pad.name.replace(/^special:?/, ""))}
    />
  );
}

const LAYOUTS: Record<string, string> = {
  dwindle: "square.split.bottomrightquarter",
  master: "rectangle.leadinghalf.filled",
  scrolling: "rectangle.split.3x1",
  monocle: "rectangle",
};

function Layout(props: ModuleProps) {
  const { hypr, monitor } = props;
  const layout = hypr.workspaces.find((workspace) => (monitor ? workspace.id === monitor.workspace : workspace.focused))?.layout;
  if (!layout) return null;
  const text = formatted(props.options, { first: layout, layout });
  return <Label props={props} icon={text === undefined ? (LAYOUTS[layout] ?? "rectangle.split.2x1") : undefined} text={text ?? layout} />;
}

function Submap(props: ModuleProps) {
  const { hypr, colors } = props;
  if (!hypr.submap) return null;
  const text = formatted(props.options, { first: hypr.submap });
  const style = { color: colors.accentText, background: colors.accent, ...props.options.style };
  return (
    <Label
      props={{ ...props, options: { ...props.options, style } }}
      icon={text === undefined ? "keyboard" : undefined}
      text={text ?? hypr.submap}
      onClick={() => hypr.dispatch("submap", "reset")}
    />
  );
}

// on a display without the focus its the one that had it last
function windowOn(hypr: Hyprcider, monitor?: HyprciderMonitor): HyprciderWindow | undefined {
  if (!monitor || (monitor.focused && hypr.activeWindow)) return hypr.activeWindow ?? undefined;
  const there = hypr.windows.filter((window) => window.workspace === (monitor.special ?? monitor.workspace));
  return there.sort((a, b) => a.recent - b.recent)[0];
}

function WindowTitle(props: ModuleProps) {
  const window = windowOn(props.hypr, props.monitor);
  if (!window) return null;
  const { app } = window;
  const title = window.title.replace(/\s+/g, " ").trim();
  const text = formatted(props.options, { first: title, title, initialTitle: title, class: window.class, initialClass: window.class }) ?? (title || app);
  // leave room for the modules on both sides
  const maxWidth = Math.min(700, Math.max(120, (props.monitor?.workArea.width ?? 1440) - 1040));
  return <Label props={props} text={text} maxWidth={maxWidth} />;
}

function Cpu(props: ModuleProps) {
  const { cpu } = useSystemStats();
  const state = levelOf(props.options.states, cpu, false);
  const usage = Math.round(cpu);
  const text = formatted(props.options, { first: usage, usage, icon: pick(props.options.icons, cpu) }, state);
  return <Label props={props} icon={text === undefined ? "cpu" : undefined} text={text ?? `${usage}%`} state={state} warning={cpu >= 85} />;
}

function Memory(props: ModuleProps) {
  const { memoryPercent, memoryUsedGB: used, memoryTotalGB: total } = useSystemStats();
  const state = levelOf(props.options.states, memoryPercent, false);
  const percentage = Math.round(memoryPercent);
  const values = { first: percentage, percentage, used, total, avail: total - used, icon: pick(props.options.icons, memoryPercent) };
  const text = formatted(props.options, values, state);
  return <Label props={props} icon={text === undefined ? "memorychip" : undefined} text={text ?? `${percentage}%`} state={state} warning={memoryPercent >= 90} />;
}

function Disk(props: ModuleProps) {
  const { usedPercent, usedGB, freeGB, totalGB } = useDisk();
  const state = levelOf(props.options.states, usedPercent, false);
  const used = Math.round(usedPercent);
  const size = (gb: number) => `${Math.round(gb)}G`;
  const values = { first: used, percentage_used: used, percentage_free: 100 - used, used: size(usedGB), free: size(freeGB), total: size(totalGB), path: "/" };
  const text = formatted(props.options, values, state);
  return <Label props={props} icon={text === undefined ? "internaldrive" : undefined} text={text ?? size(freeGB)} state={state} warning={usedPercent >= 95} />;
}

function Network(props: ModuleProps) {
  const { connected, interfaceType, interfaceName, ip } = useNetwork();
  const state = !connected ? "disconnected" : interfaceType === "wifi" ? "wifi" : "ethernet";
  // macos keeps the name and strength of the network from apps
  const values = { first: interfaceName, ifname: interfaceName, ipaddr: ip, essid: "Wi-Fi", icon: pick(props.options.icons, 100, state) };
  const { options } = props;
  const clean = (format?: string) => format?.replace(/\s*\(?\{(?:signalStrength|signaldBm|frequency)[^}]*\}\s*(?:%|dBm|GHz)?\)?/g, "");
  const formats = Object.fromEntries(Object.entries(options.formats ?? {}).map(([name, format]) => [name, clean(format)!]));
  const text = formatted({ ...options, format: clean(options.format), formats }, values, state);
  const icon = !connected ? "wifi.slash" : state === "wifi" ? "wifi" : "cable.connector";
  return <Label props={props} icon={text === undefined ? icon : undefined} text={text} state={state} warning={!connected} />;
}

const run = (...command: string[]) => void Bun.spawn(command, { stdout: "ignore", stderr: "ignore" });

function Volume(props: ModuleProps) {
  const { volume, muted, deviceName } = useAudio();
  const off = muted || volume <= 0;
  const values = { first: Math.round(volume), volume: Math.round(volume), desc: deviceName, icon: pick(props.options.icons, volume) };
  const text = formatted(props.options, values, muted ? "muted" : undefined);
  const icon = off ? "speaker.slash.fill" : volume < 34 ? "speaker.wave.1.fill" : volume < 67 ? "speaker.wave.2.fill" : "speaker.wave.3.fill";
  return (
    <Label
      props={props}
      icon={text === undefined ? icon : undefined}
      text={text ?? (off ? undefined : `${Math.round(volume)}%`)}
      state={muted ? "muted" : undefined}
      onClick={() => run("osascript", "-e", "set volume output muted not (output muted of (get volume settings))")}
      onScroll={(deltaY) => deltaY && run("osascript", "-e", `set volume output volume ${Math.round(Math.min(100, Math.max(0, volume + (deltaY > 0 ? 3 : -3))))}`)}
    />
  );
}

function Battery(props: ModuleProps) {
  const { hasBattery, percent, charging, pluggedIn } = useBattery();
  if (!hasBattery) return null;
  const level = charging ? undefined : levelOf(props.options.states, percent, true);
  const full = pluggedIn && percent >= 100;
  const status = full ? "full" : charging ? "charging" : pluggedIn ? "plugged" : "discharging";
  const capacity = Math.round(percent);
  const values = { first: capacity, capacity, icon: pick(props.options.icons, percent, status), time: "" };
  const text = formatted(props.options, values, level && `${status}-${level}`, level, status);
  const icon = charging ? "battery.100.bolt" : `battery.${Math.round(percent / 25) * 25}`;
  const styled = [level, status].find((state) => state && props.options.styles?.[state]);
  return <Label props={props} icon={text === undefined ? icon : undefined} text={text ?? `${capacity}%`} state={styled} warning={percent <= 15 && !pluggedIn} />;
}

function Clock(props: ModuleProps) {
  const { now } = useClock();
  const text = formatted({ format: "{:%a %b %-d  %H:%M}", ...props.options }, { first: now });
  return <Label props={props} text={text} />;
}

function panel(dispatcher: string, icon: string) {
  return function Panel(props: ModuleProps) {
    const text = formatted(props.options, {});
    return <Label props={props} icon={text === undefined ? icon : undefined} text={text} onClick={() => props.hypr.dispatch(dispatcher)} />;
  };
}

const MODULES: Record<ModuleName, ComponentFn<ModuleProps>> = {
  workspaces: Workspaces,
  scratchpad: Scratchpad,
  layout: Layout,
  submap: Submap,
  window: WindowTitle,
  cpu: Cpu,
  memory: Memory,
  disk: Disk,
  network: Network,
  volume: Volume,
  battery: Battery,
  clock: Clock,
  overview: panel("overview", "square.grid.2x2"),
  search: panel("windowsearch", "magnifyingglass"),
  shortcuts: panel("cheatsheet", "command"),
  text: (props) => <Label props={props} text={fill(props.options.format ?? "", {})} />,
};

export interface HyprciderBarProps {
  id?: string;
  position?: "top" | "bottom";
  height?: number;
  margin?: number; // around the bar
  offset?: number; // for a second bar on the same edge
  radius?: number;
  spacing?: number;
  padding?: number;
  displays?: (monitor: HyprciderMonitor) => boolean;
  colors?: Partial<HyprciderBarColors>;
  text?: ModuleStyle; // for every module
  left?: Module[];
  center?: Module[];
  right?: Module[];
}

function OneBar({
  id = "hyprcider-bar",
  position = "top",
  height = 30,
  margin = 0,
  offset = 0,
  radius = 0,
  spacing = 4,
  padding = 6,
  colors: custom,
  text = {},
  left = [],
  center = [],
  right = [],
  monitor,
  hypr,
}: HyprciderBarProps & { monitor?: HyprciderMonitor; hypr: Hyprcider }) {
  const colors = barColors(hypr, custom);
  useReservedEdges(monitor ? { [position]: height + margin } : {}, monitor?.name);

  const group = (modules: Module[]): Child =>
    modules.map((module, index) => {
      if (typeof module === "function") {
        const Own = module;
        return <Own key={index} monitor={monitor} />;
      }
      const options = typeof module === "string" ? { type: module } : module;
      const Known = MODULES[options.type];
      if (!Known) throw new Error(`"${options.type}" isn't a module. Use ${Object.keys(MODULES).join(", ")}.`);
      return <Known key={index} options={options} colors={colors} base={text} height={height} monitor={monitor} hypr={hypr} />;
    });

  const area = monitor?.workArea;
  const roomy = !area || area.width >= 1250; // else the middle gives way to the right side
  // quickzsh cant put a bar on one display but it can put it at a point
  const place = area
    ? {
        screen: "primary" as const,
        x: area.x + margin,
        y: position === "top" ? area.y + offset + margin : area.y + area.height - offset - margin - height,
        width: area.width - margin * 2,
      }
    : { screen: "all" as const, anchor: `${position}-left` as const, marginX: 0, marginY: offset + margin, width: "100%" as const, reserveSpace: true };

  return (
    <Surface
      id={monitor ? `${id}-${monitor.name}` : id}
      {...place}
      height={height}
      radius={radius}
      level="floating"
      background={colors.bar}
      rememberPosition={false}
    >
      <Stack height={height} align="stretch">
        <Row height={height} align="center" gap={8} paddingX={padding}>
          <Row flex={1} align="center" gap={spacing} clip>
            {group(left)}
          </Row>
          <Row align="center" gap={spacing}>
            {group(center)}
          </Row>
          <Row flex={roomy ? 1 : undefined} align="center" justify="end" gap={spacing}>
            {group(right)}
          </Row>
        </Row>
      </Stack>
    </Surface>
  );
}

// a bar on every display with that displays own workspaces
export function HyprciderBar({ displays = () => true, ...props }: HyprciderBarProps) {
  const hypr = useHyprcider();
  const shown = hypr.monitors.filter(displays);
  // without hyprcider its a plain bar but give it a moment to answer
  const [alone, setAlone] = useState(false);
  useEffect(() => {
    if (hypr.connected) return setAlone(false);
    const timer = setTimeout(() => setAlone(true), 600);
    return () => clearTimeout(timer);
  }, [hypr.connected]);
  if (hypr.monitors.length === 0) return alone ? <OneBar key="all" {...props} hypr={hypr} /> : null;
  return (
    <>
      {shown.map((monitor) => (
        <OneBar key={monitor.name} {...props} monitor={monitor} hypr={hypr} />
      ))}
    </>
  );
}

export function BarPreview({ colors: custom }: { colors?: Partial<HyprciderBarColors> }) {
  const colors = barColors({ colors: { active: [], inactive: [] } }, custom);
  const line = (width: number) => <Box width={width} height={4} radius={2} background={colors.mutedText} />;
  return (
    <Stack width={216} height={122} background="#2a2f3a">
      <Row position="absolute" x={0} y={0} width={216} height={16} align="center" gap={4} paddingX={6} background={colors.bar}>
        <Box width={12} height={9} radius={3} background={colors.accent} />
        {line(6)}
        {line(6)}
        <Row flex={1} justify="center">
          {line(44)}
        </Row>
        {line(12)}
        {line(18)}
      </Row>
      <Box position="absolute" x={8} y={24} width={98} height={90} radius={6} background="#ffffff1a" borderColor={colors.accent} borderWidth={1.5} />
      <Box position="absolute" x={112} y={24} width={96} height={42} radius={6} background="#ffffff12" />
      <Box position="absolute" x={112} y={72} width={96} height={42} radius={6} background="#ffffff12" />
    </Stack>
  );
}
