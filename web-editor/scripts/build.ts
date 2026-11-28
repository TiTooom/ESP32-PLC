// Writes the page to dist/, where the build of the firmware takes it.
import { mkdirSync, writeFileSync } from "node:fs";
import { fileURLToPath } from "node:url";
import { gzipSync } from "node:zlib";
import { buildPage } from "./page.ts";

const folder = new URL("../dist/", import.meta.url);
const { html, policy } = await buildPage();
mkdirSync(folder, { recursive: true });
writeFileSync(new URL("index.html", folder), html);
writeFileSync(new URL("policy.txt", folder), policy);
console.log(`${fileURLToPath(folder)}: ${gzipSync(html).length} bytes compressed`);
