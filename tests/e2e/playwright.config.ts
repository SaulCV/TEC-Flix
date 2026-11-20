import { defineConfig, devices } from '@playwright/test';

const PUERTO_WEB = 5173;
const URL_WEB = process.env.BASE_URL ?? `http://localhost:${PUERTO_WEB}`;
const EN_CI = !!process.env.CI;

export default defineConfig({
  testDir: './tests',
  fullyParallel: true,
  forbidOnly: EN_CI,
  retries: EN_CI ? 2 : 1,
  workers: EN_CI ? 1 : 2,
  reporter: EN_CI ? [['html', { open: 'never' }], ['github']] : 'html',

  use: {
    baseURL: URL_WEB,
    trace: 'on-first-retry',
    screenshot: 'only-on-failure',
  },

  // WebKit se excluye: falla al arrancar en Windows. Chromium y Firefox cubren los motores principales.
  projects: [
    { name: 'chromium', use: { ...devices['Desktop Chrome'] } },
    { name: 'firefox', use: { ...devices['Desktop Firefox'] } },
  ],

  // Levanta la web antes de las pruebas. En CI usa la versión compilada, como en producción;
  // en local reutiliza la que ya esté corriendo. Si se indica BASE_URL, no levanta nada.
  webServer: process.env.BASE_URL
    ? undefined
    : {
        command: EN_CI
          ? `npm run build && npm run preview -- --port ${PUERTO_WEB} --strictPort`
          : `npm run dev -- --port ${PUERTO_WEB} --strictPort`,
        cwd: '../../node/web',
        url: URL_WEB,
        reuseExistingServer: !EN_CI,
        timeout: 120_000,
      },
});