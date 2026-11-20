import { Page, expect } from '@playwright/test';

// Cuenta demo de la app (definida en node/web/src/userMocks.ts).
// Se puede cambiar con variables de entorno cuando la web use la API de usuarios real.
export const CUENTA_DEMO = {
  email: process.env.E2E_EMAIL ?? 'demo@tecflix.com',
  password: process.env.E2E_PASSWORD ?? 'TecFlix123!',
};

// Llena y envía el formulario de inicio de sesión, sin verificar el resultado
export async function iniciarSesion(page: Page, email: string, password: string): Promise<void> {
  await page.goto('/');
  await page.locator('.login-email').fill(email);
  await page.locator('.login-password').fill(password);
  await page.locator('.login-submit').click();
}

// Inicia sesión con la cuenta demo y espera a que cargue el catálogo
export async function iniciarSesionDemo(page: Page): Promise<void> {
  await iniciarSesion(page, CUENTA_DEMO.email, CUENTA_DEMO.password);
  await expect(page.locator('.catalog-page')).toBeVisible();
}