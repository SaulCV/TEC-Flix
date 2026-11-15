import { Page, expect } from '@playwright/test';

// Cuenta demo pública de la app. Se puede cambiar con variables de entorno.
const EMAIL = process.env.E2E_EMAIL ?? 'demo@tecflix.com';
const PASSWORD = process.env.E2E_PASSWORD ?? 'TecFlix123!';

export async function iniciarSesion(page: Page): Promise<void> {
  await page.goto('/');
  await page.locator('.login-email').fill(EMAIL);
  await page.locator('.login-password').fill(PASSWORD);
  await page.locator('.login-submit').click();

  // Espera a que el login desaparezca, es decir, que entró a la app
  await expect(page.locator('.login-submit')).toBeHidden();
}