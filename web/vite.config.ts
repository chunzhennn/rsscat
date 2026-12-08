import { defineConfig } from 'vite';
import react from '@vitejs/plugin-react';
import tailwindcss from '@tailwindcss/vite';
import path from 'node:path';

export default defineConfig({
  plugins: [react(), tailwindcss()],
  resolve: {
    alias: {
      '@': path.resolve(__dirname, 'src'),
    },
  },
  build: {
    rollupOptions: {
      output: {
        manualChunks: {
          'react-vendor': ['react', 'react-dom', 'react-router-dom', '@tanstack/react-query'],
          motion: ['motion'],
          codemirror: [
            '@codemirror/view',
            '@codemirror/state',
            '@codemirror/language',
            '@codemirror/autocomplete',
            '@codemirror/commands',
            '@codemirror/lint',
            '@lezer/highlight',
          ],
        },
      },
    },
  },
  server: {
    port: 5173,
    proxy: {
      '/api': {
        target: process.env.RSSCAT_API_ORIGIN || 'http://127.0.0.1:8080',
        changeOrigin: false,
      },
      '/healthz': {
        target: process.env.RSSCAT_API_ORIGIN || 'http://127.0.0.1:8080',
        changeOrigin: false,
      },
    },
  },
});
