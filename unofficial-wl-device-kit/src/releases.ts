// Looking up published releases on GitHub.

export const RELEASE_OWNER = "worklouder";

export interface ReleaseAsset {
    name: string;
    url: string;
    size: number;
}

export interface Release {
    tag: string;
    prerelease: boolean;
    assets: ReleaseAsset[];
}

/** Releases of one repository of the vendor's GitHub organisation, newest first. */
export async function listReleases(repository: string): Promise<Release[]> {
    const response = await fetch(`https://api.github.com/repos/${RELEASE_OWNER}/${encodeURIComponent(repository)}/releases`, {
        headers: { Accept: "application/vnd.github+json", "User-Agent": "unofficial-wl-device-kit" },
    });
    if (!response.ok) {
        throw new Error(`GitHub answered ${response.status} for ${repository}`);
    }
    const data = (await response.json()) as any[];
    return data.map((release) => ({
        tag: String(release.tag_name),
        prerelease: Boolean(release.prerelease),
        assets: (release.assets ?? []).map((asset: any) => ({
            name: String(asset.name),
            url: String(asset.browser_download_url),
            size: Number(asset.size),
        })),
    }));
}

/** The firmware image of a release: its `.bin` asset. */
export function firmwareAsset(release: Release): ReleaseAsset | undefined {
    return release.assets.find(({ name }) => /\.bin$/i.test(name));
}
