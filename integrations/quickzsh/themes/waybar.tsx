// a start from your waybar config and this file is yours
// run quickzsh reload after changing the waybar files
import { BarPreview, fromWaybar, WaybarBars } from "../hyprcider/index";

const waybar = fromWaybar("~/.config/waybar");

export const available = waybar.bars.length > 0;
export const summary = waybar.skipped.length > 0 ? `Your Waybar, ${waybar.skipped.length} parts left out` : "Your Waybar";
export const preview = <BarPreview colors={waybar.bars[0]?.colors} />;

export default function WaybarTheme() {
  return <WaybarBars waybar={waybar} />;
}
