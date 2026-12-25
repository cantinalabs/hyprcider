// switches bluetooth on with 1 and off with 0
import { dlopen } from "bun:ffi";

const { symbols } = dlopen("/System/Library/Frameworks/IOBluetooth.framework/IOBluetooth", {
  IOBluetoothPreferenceSetControllerPowerState: { args: ["i32"], returns: "void" },
});
symbols.IOBluetoothPreferenceSetControllerPowerState(process.argv[2] === "1" ? 1 : 0);
await Bun.sleep(800); // it is sent when the process has time to
