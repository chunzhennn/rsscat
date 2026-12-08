import '@testing-library/jest-dom/vitest';
import { vi } from 'vitest';

// Provide a clean default fetch stub for MascotProvider's optional /mascot/manifest.json probe
if (!globalThis.fetch) {
  globalThis.fetch = vi.fn();
}
