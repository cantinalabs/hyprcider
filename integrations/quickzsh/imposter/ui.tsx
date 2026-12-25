/** @jsxImportSource quickzsh */
// the small pieces everything is made of
import { Box, Circle, Column, Icon, Path, Row, Slider, Spacer, Stack, Text, useState, type BoxProps, type Child, type FontWeight } from "quickzsh";
import { alpha, useTheme } from "./theme";

export function Say({ children, size = 13, weight = "regular", color, muted, width, maxWidth, align, mono, maxLines, flex }: {
  children?: string | number | (string | number)[];
  size?: number;
  weight?: FontWeight;
  color?: string;
  muted?: boolean;
  width?: number;
  maxWidth?: number;
  align?: "left" | "center" | "right";
  mono?: boolean;
  maxLines?: number;
  flex?: number;
}) {
  const t = useTheme();
  const text = (Array.isArray(children) ? children.join("") : String(children ?? "")).replace(/\s*\n\s*/g, " ");
  return (
    <Text
      text={text}
      size={size}
      weight={weight}
      color={color ?? (muted ? t.muted : t.ink)}
      font={mono ? undefined : t.font}
      monospace={mono}
      tabular
      width={width}
      maxWidth={maxWidth}
      textAlign={align}
      maxLines={maxLines}
      flex={flex}
    />
  );
}

export function Card({ children, onClick, ...props }: BoxProps) {
  const t = useTheme();
  return (
    <Column
      background={t.raised}
      borderColor={t.rim}
      borderWidth={1}
      radius={12}
      padding={14}
      align="stretch"
      hover={onClick && { background: t.raisedHover }}
      onClick={onClick}
      {...props}
    >
      {children}
    </Column>
  );
}

export function Round({ icon, onClick, size = 42, glyph = 15, active, color, background }: {
  icon: string;
  onClick?: () => void;
  size?: number;
  glyph?: number;
  active?: boolean;
  color?: string;
  background?: string;
}) {
  const t = useTheme();
  return (
    <Stack
      width={size}
      height={size}
      radius={size / 2}
      background={active ? t.accent : (background ?? "#ffffff00")}
      hover={onClick && { background: active ? t.accentHover : t.raisedHover }}
      press={onClick && { scale: 0.92 }}
      onClick={onClick}
    >
      <Icon name={icon} size={glyph} weight="medium" color={active ? t.accentText : (color ?? t.ink)} />
    </Stack>
  );
}

export function Gauge({ value, size = 44, stroke = 3, color, icon, children }: {
  value: number;
  size?: number;
  stroke?: number;
  color?: string;
  icon?: string;
  children?: Child;
}) {
  const t = useTheme();
  return (
    <Stack width={size} height={size}>
      <Circle
        size={size - stroke}
        width={size}
        height={size}
        stroke={color ?? t.ink}
        strokeWidth={stroke}
        trackColor={t.dim}
        lineCap="round"
        progress={Math.max(0, Math.min(1, value || 0))}
      />
      {icon ? <Icon name={icon} size={size * 0.34} color={t.ink} /> : children}
    </Stack>
  );
}

// a filled bar with its icon inside that can be dragged
export function Level({ icon, value, label, width, height = 42, onChange, onIcon, onMore }: {
  icon: string;
  value: number;
  label: string;
  width: number;
  height?: number;
  onChange: (value: number) => void;
  onIcon?: () => void;
  onMore?: () => void;
}) {
  const t = useTheme();
  const [held, hold] = useState<number | null>(null);
  const shown = held ?? value;
  const covered = (at: number) => shown * width > at; // text over the accent takes its colour
  return (
    <Box width={width} height={height} radius={height / 2} background={t.raised} clip>
      <Box position="absolute" x={0} y={0} width={Math.max(height, shown * width)} height={height} radius={height / 2} background={t.accent} spring={held === null ? "snappy" : "none"} />
      <Slider
        position="absolute"
        x={height}
        y={0}
        width={width - height - (onMore ? 34 : 0)}
        height={height}
        baseHeight={height}
        hoverHeight={height}
        knobSize={0}
        showKnobOnHover={false}
        fillColor="#00000000"
        trackColor="#00000001"
        value={shown}
        onChange={(next) => {
          hold(next);
          onChange(next);
        }}
        onCommit={(next) => {
          onChange(next);
          hold(null);
        }}
      />
      <Stack position="absolute" x={0} y={0} width={height} height={height} onClick={onIcon}>
        <Icon name={icon} size={14} color={t.accentText} />
      </Stack>
      <Row position="absolute" x={width - 90} y={0} width={onMore ? 60 : 76} height={height} align="center" justify="end">
        <Say size={13} weight="semibold" color={covered(width - 50) ? t.accentText : t.ink}>{label}</Say>
      </Row>
      {onMore && (
        <Stack position="absolute" x={width - 32} y={0} width={28} height={height} onClick={onMore}>
          <Icon name="chevron.right" size={10} color={covered(width - 18) ? t.accentText : t.muted} />
        </Stack>
      )}
    </Box>
  );
}

export function Spark({ values, width, height, color }: { values: number[]; width: number; height: number; color?: string }) {
  const t = useTheme();
  const points = values.length > 1 ? values : [0, 0];
  const at = (value: number, index: number) => `${((index / (points.length - 1)) * width).toFixed(1)} ${(height - 1 - (Math.min(100, value) / 100) * (height - 2)).toFixed(1)}`;
  return (
    <Path
      d={`M ${points.map(at).join(" L ")}`}
      viewBox={[0, 0, width, height]}
      width={width}
      height={height}
      stroke={color ?? t.accent}
      strokeWidth={1.5}
      fill="#00000000"
      lineCap="round"
      lineJoin="round"
    />
  );
}

export function Rule({ width }: { width?: number }) {
  return <Box height={1} width={width} background="#ffffff20" />;
}

export function Fact({ label, value }: { label: string; value: string }) {
  return (
    <Row height={22} align="center">
      <Say size={11} muted>{label}</Say>
      <Spacer flex={1} />
      <Say size={11} weight="medium" maxWidth={210}>{value}</Say>
    </Row>
  );
}

export function Pill({ label, onClick, active, icon }: { label: string; onClick: () => void; active?: boolean; icon?: string }) {
  const t = useTheme();
  return (
    <Row
      height={30}
      paddingX={14}
      gap={6}
      align="center"
      radius={15}
      background={active ? t.accent : t.raisedHover}
      hover={{ background: active ? t.accentHover : t.rim }}
      press={{ scale: 0.96 }}
      onClick={onClick}
    >
      {icon && <Icon name={icon} size={11} color={active ? t.accentText : t.ink} />}
      <Say size={11} weight="medium" color={active ? t.accentText : t.ink}>{label}</Say>
    </Row>
  );
}

// shows as many rows as fit and moves through the rest
export function List<T>({ items, rowHeight, height, gap = 2, row, empty }: {
  items: T[];
  rowHeight: number;
  height: number;
  gap?: number;
  row: (item: T, index: number) => Child;
  empty?: string;
}) {
  const [from, move] = useState(0);
  const [, setRest] = useState({ distance: 0 });
  const fits = Math.max(1, Math.floor((height + gap) / (rowHeight + gap)));
  const first = Math.max(0, Math.min(from, items.length - fits));
  if (!items.length) {
    return (
      <Stack height={height}>
        <Say size={12} muted>{empty ?? ""}</Say>
      </Stack>
    );
  }
  return (
    <Column
      height={height}
      gap={gap}
      align="stretch"
      clip
      onScroll={(delta) =>
        setRest((rest) => {
          const distance = rest.distance - delta;
          const rows = Math.trunc(distance / rowHeight);
          if (rows) move(Math.max(0, Math.min(items.length - fits, first + rows)));
          return { distance: distance - rows * rowHeight };
        })
      }
    >
      {items.slice(first, first + fits).map((item, index) => row(item, first + index))}
    </Column>
  );
}

// what has been typed with a mark at its end
export function Typed({ text, hint, size }: { text: string; hint: string; size: number }) {
  const t = useTheme();
  const mark = <Box width={2} height={size + 2} radius={1} background={t.accent} animate="pulse" />;
  return (
    <Row gap={2} align="center">
      {!text && mark}
      <Say size={size} muted={!text}>{text || hint}</Say>
      {text && mark}
    </Row>
  );
}

export const tint = (color: string, amount: number) => alpha(color, amount);
