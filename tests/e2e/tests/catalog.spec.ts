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
    await expect(page.getByRole('button', { name: 'Página siguiente' })).toBeDisabled();

    await page.getByRole('combobox', { name: 'Videos por página' }).selectOption('10');
    await expect(page.locator('.video-card')).toHaveCount(10);
    await expect(page.getByRole('button', { name: 'Página siguiente' })).toBeEnabled();
    await page.getByRole('button', { name: 'Página siguiente' }).click();

    await expect(page.locator('.pagination .page-button.active')).toHaveText('2');
    await expect(page.locator('.video-card')).toHaveCount(10);
    await expect(page.locator('.video-title').first()).toHaveText('Paisajes de Costa Rica');
  });

  test('abre el reproductor con la fuente pública de prueba cuando falta url_stream', async ({ page }) => {
    const streamUrl = 'https://storage.googleapis.com/shaka-demo-assets/angel-one/dash.mpd';
    await page.route(streamUrl, (route) => route.abort());
    const streamRequest = page.waitForRequest((request) => request.url() === streamUrl);
    const video = page.locator('.video-card').filter({ hasText: 'Cocina rápida para estudiantes' });
    await video.getByRole('button', { name: 'Reproducir Cocina rápida para estudiantes' }).click();

    const player = page.getByRole('dialog', { name: 'Cocina rápida para estudiantes' });
    await expect(player).toBeVisible();
    expect((await streamRequest).url()).toBe(streamUrl);
    await expect(player.locator('video')).toHaveAttribute('controls', '');
    await expect(player.getByText('Fuente: video de prueba público')).toBeVisible();
    await player.getByRole('button', { name: 'Cerrar reproductor' }).click();
    await expect(player).toHaveCount(0);
  });

  test('prioriza url_stream del video sobre la fuente de prueba', async ({ page }) => {
    const streamUrl = 'https://streams.example.test/video-01/manifest.mpd';
    await page.route(streamUrl, (route) => route.abort());
    const streamRequest = page.waitForRequest((request) => request.url() === streamUrl);
    const video = page.locator('.video-card').filter({ hasText: 'Atajos de Git para proyectos' });
    await video.getByRole('button', { name: 'Reproducir Atajos de Git para proyectos' }).click();

    const player = page.getByRole('dialog', { name: 'Atajos de Git para proyectos' });
    await expect(player).toBeVisible();
    expect((await streamRequest).url()).toBe(streamUrl);
    await expect(player.getByText('Fuente: transmisión del video')).toBeVisible();
    await expect(player.getByText('Fuente: video de prueba público')).toHaveCount(0);
  });

  test('envía usuario, página y límite a la API al paginar', async ({ page }) => {
    const catalogRequests: string[] = [];
    page.on('request', (request) => {
      if (new URL(request.url()).pathname === '/videos') catalogRequests.push(request.url());
    });

    await page.getByRole('combobox', { name: 'Videos por página' }).selectOption('10');
    await page.getByRole('button', { name: 'Página siguiente' }).click();
    await expect(page.locator('.pagination .page-button.active')).toHaveText('2');

    const lastRequest = new URL(catalogRequests[catalogRequests.length - 1]);
    expect(lastRequest.searchParams.get('user')).toBe(CUENTA_DEMO.username);
    expect(lastRequest.searchParams.get('page')).toBe('2');
    expect(lastRequest.searchParams.get('limit')).toBe('10');
  });

  test('edita metadata de un video propio', async ({ page }) => {
    const video = page.locator('.video-card').filter({ hasText: 'Atajos de Git para proyectos' });
    await video.getByRole('button', { name: 'Editar Atajos de Git para proyectos' }).click();

    const dialog = page.getByRole('dialog', { name: 'Editar video' });
    await dialog.getByLabel('Título').fill('Atajos de Git actualizados');
    await dialog.getByLabel('Tema').fill('Productividad');
    await dialog.getByLabel('Visibilidad').selectOption('privado');
    await dialog.getByLabel(/Etiquetas/).fill('git, productividad');
    await dialog.getByRole('button', { name: 'Guardar cambios' }).click();

    const updatedVideo = page.locator('.video-card').filter({ hasText: 'Atajos de Git actualizados' });
    await expect(updatedVideo.locator('.video-category')).toHaveText('Productividad');
    await expect(updatedVideo.locator('.access-badge')).toHaveText('privado');
    await expect(updatedVideo.locator('.video-tags')).toContainText('productividad');
  });

  test('requiere confirmar la eliminación de un video propio', async ({ page }) => {
    const video = page.locator('.video-card').filter({ hasText: 'Notas sobre estructura de datos' });
    await video.getByRole('button', { name: 'Eliminar Notas sobre estructura de datos' }).click();

    const dialog = page.getByRole('dialog', { name: '¿Eliminar este video?' });
    await expect(dialog).toBeVisible();
    await dialog.getByRole('button', { name: 'Cancelar' }).click();
    await expect(video).toBeVisible();

    await video.getByRole('button', { name: 'Eliminar Notas sobre estructura de datos' }).click();
    await page.getByRole('dialog').getByRole('button', { name: 'Confirmar eliminación' }).click();

    await expect(page.locator('.video-card')).toHaveCount(TOTAL_VIDEOS - 1);
    await expect(page.getByText('Notas sobre estructura de datos')).toHaveCount(0);
  });
});
