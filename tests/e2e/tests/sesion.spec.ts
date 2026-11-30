import { test, expect } from '@playwright/test';
import { iniciarSesionDemo } from './helpers/auth';

test.describe('Sesión del usuario', () => {
  test('cerrar sesión vuelve a la pantalla de inicio de sesión', async ({ page }) => {
    await iniciarSesionDemo(page);

    await page.locator('.user-menu').getByRole('button', { name: 'Cerrar sesión' }).click();

    await expect(page.locator('.login-email')).toBeVisible();
    await expect(page.locator('.catalog-page')).toBeHidden();
  });

  test('después de cerrar sesión el formulario queda vacío', async ({ page }) => {
    await iniciarSesionDemo(page);
    await page.locator('.user-menu').getByRole('button', { name: 'Cerrar sesión' }).click();

    await expect(page.locator('.login-email')).toHaveValue('');
    await expect(page.locator('.login-password')).toHaveValue('');
    await page.reload();
    await expect(page.locator('.login-email')).toBeVisible();
    await expect(page.locator('.catalog-page')).toBeHidden();
  });

  test('mantiene la sesión iniciada al refrescar la página', async ({ page }) => {
    await iniciarSesionDemo(page);

    await page.reload();

    await expect(page.locator('.catalog-page')).toBeVisible();
    await expect(page.locator('.user-menu')).toContainText('Hola, demo');
    await expect(page.locator('.login-email')).toBeHidden();
  });
});