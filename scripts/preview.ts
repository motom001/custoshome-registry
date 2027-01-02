// What a preview shows: the change it would make, or the reason why it refuses. The runner throws the refusal, so
// that the app ends the call before anybody is asked; a test reads the text either way.

export async function previewText<I>(
  tool: { preview?: (input: I) => Promise<string> | string },
  input: I,
): Promise<string> {
  try {
    return await tool.preview!(input);
  } catch (e) {
    if (e instanceof Error && e.name === "PreviewRefused" && "text" in e) return String(e.text);
    throw e;
  }
}
