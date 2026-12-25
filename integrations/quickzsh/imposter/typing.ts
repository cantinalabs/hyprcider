// quickzsh windows cant take the keyboard so while something is typed every key is a shortcut
import { useHotkeys } from "quickzsh";

const PLAIN = "abcdefghijklmnopqrstuvwxyz0123456789-=[];',./";
const SHIFTED = "ABCDEFGHIJKLMNOPQRSTUVWXYZ)!@#$%^&*(_+{}:\"<>?";

export function useTyping(text: string, change: (text: string) => void, others: Record<string, () => void> = {}, active = true) {
  const keys: Record<string, () => void> = {};
  if (active) {
    [...PLAIN].forEach((key, index) => {
      keys[key] = () => change(text + key);
      keys[`shift+${key}`] = () => change(text + SHIFTED[index]);
    });
    keys.space = () => change(`${text} `);
    keys.left = keys["ctrl+h"] = () => change(text.slice(0, -1)); // quickzsh has no name for the delete key
    keys["ctrl+w"] = () => change(text.replace(/\S*\s*$/, ""));
    keys["ctrl+u"] = () => change("");
    Object.assign(keys, others);
  }
  useHotkeys(keys);
}
