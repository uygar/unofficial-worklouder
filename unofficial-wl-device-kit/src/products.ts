// Which Work Louder product a USB product id belongs to.

export const WORK_LOUDER_VID = 0x303a;
export const MANUFACTURER_NAMES = ["Work Louder", "Work_Louder"];
/** HID usage page of the vendor interface that carries the RPC channel. */
export const VENDOR_USAGE_PAGE = 0xff00;

export type KeyLayout = "ansi" | "iso" | "universal" | "unknown";

export interface Product {
    pid: number;
    id: string;
    name: string;
    layout: KeyLayout;
}

export const PRODUCTS: readonly Product[] = [
    { pid: 0x8294, id: "nomad_e", name: "Nomad E", layout: "ansi" },
    { pid: 0x8295, id: "nomad_e", name: "Nomad E", layout: "iso" },
    { pid: 0x1001, id: "nomad_e", name: "Nomad E (legacy id)", layout: "unknown" },
    { pid: 0x8371, id: "nomad_e_v2", name: "Nomad E V2", layout: "ansi" },
    { pid: 0x8370, id: "nomad_e_v2", name: "Nomad E V2", layout: "iso" },
    { pid: 0x8296, id: "knob", name: "Knob", layout: "ansi" },
    { pid: 0x82e3, id: "knob", name: "Knob", layout: "iso" },
    { pid: 0x8396, id: "knob_f1", name: "Knob F1", layout: "ansi" },
    { pid: 0x8397, id: "knob_f1", name: "Knob F1", layout: "iso" },
    { pid: 0x8297, id: "creator_micro_v2_base", name: "Creator Micro V2 Base", layout: "universal" },
    { pid: 0x8298, id: "creator_micro_v2_pro", name: "Creator Micro V2 Pro", layout: "universal" },
    { pid: 0x8360, id: "codex_micro", name: "Codex Micro", layout: "universal" },
    { pid: 0x8346, id: "xyz", name: "XYZ", layout: "ansi" },
];

export function identifyProduct(pid: number): Product | undefined {
    return PRODUCTS.find((product) => product.pid === pid);
}
