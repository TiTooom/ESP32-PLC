// The project as the board keeps it: its JSON text, compressed with gzip
// (docs/project-format.md).
import type { Project } from "./project.ts";

export const kMaxProjectBytes = 32768; // that the board keeps
const kMaxText = 4_000_000; // bytes of text: far more than a project of the largest size

export async function packProject(project: Project): Promise<Uint8Array> {
  const stream = new Blob([JSON.stringify(project)])
    .stream()
    .pipeThrough(new CompressionStream("gzip"));
  return new Uint8Array(await new Response(stream).arrayBuffer());
}

// The value of the text of a file, or undefined if it cannot be read. What it holds is
// not checked. A file of plain text is read too.
export async function unpackProject(bytes: Uint8Array): Promise<unknown> {
  try {
    const packed = bytes[0] === 0x1f && bytes[1] === 0x8b;
    let stream = new Blob([bytes as Uint8Array<ArrayBuffer>]).stream();
    if (packed) stream = stream.pipeThrough(new DecompressionStream("gzip"));
    const reader = stream.getReader();
    const decoder = new TextDecoder("utf-8", { fatal: true });
    let text = "";
    let size = 0;
    for (;;) {
      const { done, value } = await reader.read();
      if (done) break;
      size += value.length;
      if (size > kMaxText) {
        await reader.cancel();
        return undefined;
      }
      text += decoder.decode(value, { stream: true });
    }
    return JSON.parse(text + decoder.decode());
  } catch {
    return undefined;
  }
}
