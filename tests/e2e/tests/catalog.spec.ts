import { test, expect } from '@playwright/test';
import { iniciarSesionDemo } from './helpers/auth';

const TOTAL_VIDEOS = 6;

// Para cada opción de ordenamiento: qué campo se compara y cuál debe quedar primero
const ORDENAMIENTOS = [
  { opcion: 'title', nombre: 'título', campo: '.video-title', primero: 'Cocina rápida para estudiantes' },
  { opcion: 'author', nombre: 'autor', campo: '.video-author', primero: 'Ana Rojas' },
  { opcion: 'category', nombre: 'categoría', campo: '.video-category', primero: 'Comunidad' },
];

test.describe('Catálogo de videos', () => {
  test.beforeEach(async ({ page }) => {
    await iniciarSesionDemo(page);
  });

  test('muestra todos los videos con miniatura, categoría, título y autor', async ({ page }) => {
    const tarjetas = page.locator('.video-card');
    await expect(tarjetas).toHaveCount(TOTAL_VIDEOS);

    for (const tarjeta of await tarjetas.all()) {
      await expect(tarjeta.locator('.video-thumbnail')).toBeVisible();
      await expect(tarjeta.locator('.video-category')).not.toBeEmpty();
      await expect(tarjeta.locator('.video-title')).not.toBeEmpty();
      await expect(tarjeta.locator('.video-author')).not.toBeEmpty();
    }
  });

  test('por defecto ordena por título', async ({ page }) => {
    await expect(page.locator('.sort-select')).toHaveValue('title');
    await expect(page.locator('.video-title').first()).toHaveText('Cocina rápida para estudiantes');
  });

  for (const { opcion, nombre, campo, primero } of ORDENAMIENTOS) {
    test(`ordena los videos por ${nombre}`, async ({ page }) => {
      await page.locator('.sort-select').selectOption(opcion);

      // Espera a que la lista se reordene antes de leerla
      await expect(page.locator(`.video-card ${campo}`).first()).toHaveText(primero);

      const valores = await page.locator(`.video-card ${campo}`).allTextContents();
      expect(valores).toEqual([...valores].sort((a, b) => a.localeCompare(b)));
    });
  }

  test('muestra la paginación con la primera página activa', async ({ page }) => {
    const paginaActiva = page.locator('.pagination .page-button.active');
    await expect(paginaActiva).toHaveText('1');
    await expect(paginaActiva).toHaveAttribute('aria-current', 'page');
  });

  // Con 6 videos solo hay una página. Actualizar cuando la paginación venga de la API de metadata.
  test('con una sola página no permite avanzar', async ({ page }) => {
    const botones = page.locator('.pagination .page-button');
    await expect(botones.nth(1)).toBeDisabled();
    await expect(botones.nth(2)).toBeDisabled();
  });
});