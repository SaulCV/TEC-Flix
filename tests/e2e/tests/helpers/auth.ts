import { Page, expect } from '@playwright/test';
import { mockApiRoutes } from './api';

export const CUENTA_DEMO = {
  username: process.env.E2E_USERNAME ?? 'demo',
  password: process.env.E2E_PASSWORD ?? 'TecFlix123!',
};

export async function iniciarSesion(page: Page, username: string, password: string): Promise<void> {
  await mockApiRoutes(page, CUENTA_DEMO.username, CUENTA_DEMO.password);
  await page.goto('/');
  await page.locator('.login-email').fill(username);
  await page.locator('.login-password').fill(password);
  await page.locator('.login-submit').click();
}

export async function iniciarSesionDemo(page: Page): Promise<void> {
  await iniciarSesion(page, CUENTA_DEMO.username, CUENTA_DEMO.password);
  await expect(page.locator('.catalog-page')).toBeVisible();
}