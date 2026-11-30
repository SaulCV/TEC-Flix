import { test, expect, Page } from '@playwright/test';
import { CUENTA_DEMO } from './helpers/auth';
import { mockApiRoutes } from './helpers/api';

async function abrirRegistro(page: Page): Promise<void> {
  await mockApiRoutes(page, CUENTA_DEMO.username, CUENTA_DEMO.password);
  await page.goto('/');
  await page.locator('.register-link').click();
  await expect(page.getByRole('heading', { name: 'Crea tu cuenta' })).toBeVisible();
}

async function enviarRegistro(page: Page, username: string, contrasena: string): Promise<void> {
  await page.getByLabel('Nombre de usuario', { exact: true }).fill(username);
  await page.getByLabel('Contraseña', { exact: true }).fill(contrasena);
  await page.getByRole('button', { name: 'Crear cuenta' }).click();
}

function usuarioUnico(): string {
  return `prueba-${Date.now()}`;
}

test.describe('Registro de usuarios', () => {
  test('crea una cuenta nueva y entra al catálogo', async ({ page }) => {
    await abrirRegistro(page);
    const username = usuarioUnico();
    await enviarRegistro(page, username, 'ClaveSegura123');

    await expect(page.locator('.catalog-page')).toBeVisible();
    await expect(page.locator('.user-menu')).toContainText(`Hola, ${username}`);
  });

  test('no permite registrar un nombre de usuario que ya existe', async ({ page }) => {
    await abrirRegistro(page);
    await enviarRegistro(page, CUENTA_DEMO.username, 'ClaveSegura123');

    await expect(page.locator('.form-error')).toHaveText('Ya existe una cuenta con ese nombre de usuario.');
    await expect(page.locator('.catalog-page')).toBeHidden();
  });

  test('requiere una contraseña', async ({ page }) => {
    await abrirRegistro(page);
    await page.getByLabel('Nombre de usuario', { exact: true }).fill(usuarioUnico());
    await page.getByRole('button', { name: 'Crear cuenta' }).click();
    const passwordMissing = await page.getByLabel('Contraseña', { exact: true }).evaluate(
      (field: HTMLInputElement) => field.validity.valueMissing,
    );
    expect(passwordMissing).toBe(true);
    await expect(page.locator('.catalog-page')).toBeHidden();
  });

  test('permite volver al inicio de sesión', async ({ page }) => {
    await abrirRegistro(page);
    await page.getByRole('button', { name: 'Inicia sesión' }).click();
    await expect(page.locator('.login-email')).toBeVisible();
  });
});