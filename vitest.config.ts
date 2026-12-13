import { defineConfig } from "vitest/config";

export default defineConfig({
  test: {
    environment: "node",
    include: ["packages/*/tests/**/*.test.ts", "scripts/**/*.test.ts"],
    testTimeout: 20_000,
  },
});
