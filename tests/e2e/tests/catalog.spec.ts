import { test, expect } from '@playwright/test';
import { iniciarSesion } from './helpers/auth';

test.describe('Catálogo de videos', () => {
  test.beforeEach(async ({ page }) => {
    await iniciarSesion(page);
  });

  test('muestra la lista de videos', async ({ page }) => {
    await expect(page.locator('.video-list')).toBeVisible();
  });

  test('cada video muestra título y autor', async ({ page }) => {
    const primerVideo = page.locator('.video-card').first();
    await expect(primerVideo.locator('.video-title')).toBeVisible();
    await expect(primerVideo.locator('.video-author')).toBeVisible();
  });

  test('tiene ordenamiento y paginación', async ({ page }) => {
    await expect(page.locator('.sort-select')).toBeVisible();
    await expect(page.locator('.pagination')).toBeVisible();
  });
});