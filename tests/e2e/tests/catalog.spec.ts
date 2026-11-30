import { test, expect } from '@playwright/test';
import { CUENTA_DEMO, iniciarSesionDemo } from './helpers/auth';

const TOTAL_VIDEOS = 20;

test.describe('Catálogo de videos', () => {
  test.beforeEach(async ({ page }) => {
    await iniciarSesionDemo(page);
  });

  test('muestra los 20 videos con miniatura, metadata y acciones sólo para propios', async ({ page }) => {
    const tarjetas = page.locator('.video-card');
    await expect(tarjetas).toHaveCount(TOTAL_VIDEOS);

    for (const tarjeta of await tarjetas.all()) {
      await expect(tarjeta.locator('.video-thumbnail')).toBeVisible();
      await expect(tarjeta.locator('.video-category')).not.toBeEmpty();
      await expect(tarjeta.locator('.video-title')).not.toBeEmpty();
      await expect(tarjeta.locator('.video-author')).not.toBeEmpty();
    }

    const propio = tarjetas.filter({ hasText: 'Atajos de Git para proyectos' });
    await expect(propio.locator('.edit-video-button')).toBeVisible();
    await expect(propio.locator('.delete-video-button')).toBeVisible();

    const ajeno = tarjetas.filter({ hasText: 'Cocina rápida para estudiantes' });
    await expect(ajeno.locator('.edit-video-button')).toHaveCount(0);
    await expect(ajeno.locator('.delete-video-button')).toHaveCount(0);
  });

  test('muestra el espacio utilizado y disponible del perfil', async ({ page }) => {
    const storage = page.locator('.storage-card');
    await expect(storage).toContainText('Límite: 1 GB');
    await expect(storage).toContainText('Usado: 256 MB');
    await expect(storage).toContainText('Disponible: 768 MB');
    await expect(storage.getByRole('progressbar', { name: 'Espacio de almacenamiento utilizado' }))
        .toHaveAttribute('aria-valuenow', '268435456');
  });

  test('ordena inicialmente por fecha de carga descendente', async ({ page }) => {
    await expect(page.locator('.sort-select')).toHaveValue('fecha_carga');
    await expect(page.locator('.video-title').first()).toHaveText('Atajos de Git para proyectos');
    await expect(page.getByRole('button', { name: 'Cambiar a orden ascendente' })).toBeVisible();
  });

  test('ordena los videos por título y autor', async ({ page }) => {
    const sortingOptions = [
      { option: 'titulo', selector: '.video-title', firstValue: 'Atajos de Git para proyectos' },
      { option: 'autor', selector: '.video-author', firstValue: 'Ana Rojas' },
    ];

    for (const { option, selector, firstValue } of sortingOptions) {
      await page.locator('.sort-select').selectOption(option);
      if (await page.locator('.sort-direction-button').textContent() === 'Ascendente ↑') {
        await page.locator('.sort-direction-button').click();
      }
      await page.getByRole('button', { name: 'Cambiar a orden ascendente' }).click();
      await expect(page.locator(selector).first()).toHaveText(firstValue);

      const values = await page.locator(selector).allTextContents();
      expect(values).toEqual([...values].sort((a, b) => a.localeCompare(b, 'es')));
    }
  });

  test('ordena por fecha de carga ascendente', async ({ page }) => {
    await page.getByRole('button', { name: 'Cambiar a orden ascendente' }).click();
    await expect(page.locator('.video-title').first()).toHaveText('Yoga breve para estudiar');

    const dates = await page.locator('.video-upload-date').evaluateAll((elements) =>
        elements.map((element) => Date.parse(element.getAttribute('datetime') ?? '')),
    );
    expect(dates).toEqual([...dates].sort((a, b) => a - b));
  });

  test('permite cambiar de página y elegir el tamaño de página', async ({ page }) => {
    await expect(page.locator('.pagination .page-button.active')).toHaveText('1');
    await expect(page.getByRole('button', { name