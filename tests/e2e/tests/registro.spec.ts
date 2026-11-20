import { test, expect, Page } from '@playwright/test';
import { CUENTA_DEMO } from './helpers/auth';

async function abrirRegistro(page: Page): Promise<void> {
  await page.goto('/');
  await page.locator('.register-link').click();
  await expect(page.getByRole('heading', { name: 'Crea tu cuenta' })).toBeVisible();
}

async function enviarRegistro(page: Page, nombre: string, correo: string, contrasena: string): Promise<void> {
  await page.getByLabel('Nombre', { exact: true }).fill(nombre);
  await page.getByLabel('Correo electrónico', { exact: true }).fill(correo);
  await page.getByLabel('Contraseña', { exact: true }).fill(contrasena);
  await page.getByRole('button', { name: 'Crear cuenta' }).click();
}

// Correo distinto en cada ejecución para que las pruebas no dependan entre sí
function correoUnico(): string {
  return `prueba-${Date.now()}@tecflix.com`;
}

test.describe('Registro de usuarios', () => {
  test('crea una cuenta nueva y entra al catálogo', async ({ page }) => {
    await abrirRegistro(page);
    await enviarRegistro(page, 'Ana Prueba', correoUnico(), 'ClaveSegura123');

    await expect(page.locator('.catalog-page')).toBeVisible();
    await expect(page.locator('.user-menu')).toContainText('Hola, Ana Prueba');
  });

  test('no permite registrar un correo que ya existe', async ({ page }) => {
    await abrirRegistro(page);
    await enviarRegistro(page, 'Otra Persona', CUENTA_DEMO.email, 'ClaveSegura123');

    await expect(page.locator('.form-error')).toHaveText('Ya existe una cuenta con ese correo.');
    await expect(page.locator('.catalog-page')).toBeHidden();
  });

  test('no permite una contraseña de menos de 8 caracteres', async ({ page }) => {
    await abrirRegistro(page);
    await enviarRegistro(page, 'Ana Prueba', correoUnico(), 'corta');

    await expect(page.getByRole('heading', { name: 'Crea tu cuenta' })).toBeVisible();
    await expect(page.locator('.catalog-page')).toBeHidden();
  });

  test('permite volver al inicio de sesión', async ({ page }) => {
    await abrirRegistro(page);
    await page.getByRole('button', { name: 'Inicia sesión' }).click();
    await expect(page.locator('.login-email')).toBeVisible();
  });
});