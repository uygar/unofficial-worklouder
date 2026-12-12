// Types and sizes for the commands used by devices with a display.

/** Raw bytes per chunk of a media cover transfer. */
export const COVER_CHUNK_BYTES = 1536;
/** Offset the device acknowledges with when it no longer wants the cover. */
export const COVER_STOP = -3;

/** Track details for the simple media-info command. Time units are the device's; they have not been established. */
export interface MediaInfo {
    title?: string;
    artist?: string;
    duration?: number;
    elapsed?: number;
    playing?: boolean;
}

/** Fields of a media state update, named as they are on the wire. */
export interface MediaState {
    f?: true;
    present?: boolean;
    title?: string;
    artist?: string;
    art?: number;
    playing?: boolean;
    pos?: number;
    dur?: number;
}

export interface CoverOutcome {
    /** How many bytes of the image the device has acknowledged. */
    offset: number;
    /** True when the device declined the rest of the transfer. */
    stopped: boolean;
}

/** An application as the device's app manager reports it. */
export interface DeviceApp {
    bundleId: string;
    name: string;
    native: boolean | undefined;
}
