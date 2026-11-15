import { test, expect } from '@playwright/test';

test.describe('Pantalla de inicio de sesión', () => {
  test.beforeEach(async ({ page }) => {
    await page.goto('/');
  });

  test('muestra los campos y el botón de login', async ({ page }) => {
    await expect(page.locator('.login-email')).toBeVisible();
    await expect(page.locator('.login-password')).toBeVisible();
    await expect(page.locator('.login-submit')).toBeVisible();
  });

  test('muestra el enlace para registrarse', async ({ page }) => {
    await expect(page.locator('.register-link')).toBeVisible();
  });
});