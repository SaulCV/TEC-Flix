import { test, expect } from '@playwright/test';
import { CUENTA_DEMO, iniciarSesion } from './helpers/auth';

test.describe('Inicio de sesión', () => {
  test('muestra el formulario de inicio de sesión', async ({ page }) => {
    await page.goto('/');
    await expect(page.locator('.login-email')).toBeVisible();
    await expect(page.locator('.login-password')).toBeVisible();
    await expect(page.locator('.login-submit')).toBeVisible();
    await expect(page.locator('.register-link')).toBeVisible();
  });

  test('con la cuenta demo entra al catálogo', async ({ page }) => {
    await iniciarSesion(page, CUENTA_DEMO.username, CUENTA_DEMO.password);
    await expect(page.locator('.catalog-page')).toBeVisible();
    await expect(page.locator('.user-menu')).toContainText(`Hola, ${CUENTA_DEMO.username}`);
  });

  test('un usuario incorrecto muestra un error y no entra', async ({ page }) => {
    await iniciarSesion(page, `${CUENTA_DEMO.username}-incorrecto`, CUENTA_DEMO.password);
    await expect(page.locator('.form-error')).toHaveText('El nombre de usuario o la contraseña no son correctos.');
    await expect(page.locator('.catalog-page')).toBeHidden();
  });

  test('con contraseña incorrecta muestra un error y no entra', async ({ page }) => {
    await iniciarSesion(page, CUENTA_DEMO.username, 'contrasena-incorrecta');
    await expect(page.locator('.form-error')).toHaveText('El nombre de usuario o la contraseña no son correctos.');
    await expect(page.locator('.catalog-page')).toBeHidden();
  });

  test('con los campos vacíos no permite enviar el formulario', async ({ page }) => {
    await page.goto('/');
    await page.locator('.login-submit').click();

    // El navegador bloquea el envío porque los campos son obligatorios (atributo required)
    const usuarioVacio = await page.locator('.login-email').evaluate(
      (campo: HTMLInputElement) => campo.validity.valueMissing,
    );
    expect(usuarioVacio).toBe(true);
    await expect(page.locator('.catalog-page')).toBeHidden();
  });
});