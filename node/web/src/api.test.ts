import { afterEach, beforeEach, describe, expect, it, vi } from 'vitest';
import {
  createVideoMetadata,
  deleteVideoMetadata,
  deleteVideoStream,
  extractVideoIdFromStreamUrl,
  getDashManifestUrl,
  getStorageQuota,
  getVideos,
  login,
  register,
  updateVideoMetadata,
  uploadVideo,
} from './api';

function mockResponse(body: string, status = 200): Response {
  return {
    ok: status >= 200 && status < 300,
    status,
    text: async () => body,
  } as Response;
}

describe('api client', () => {
  const fetchMock = vi.fn();

  beforeEach(() => {
    fetchMock.mockReset();
    vi.stubGlobal('fetch', fetchMock);
  });

  afterEach(() => {
    vi.unstubAllGlobals();
  });

  it('inicia sesión y registra usuarios correctamente', async () => {
    fetchMock
      .mockResolvedValueOnce(mockResponse(JSON.stringify({ status: 'created' }), 201))
      .mockResolvedValueOnce(mockResponse(JSON.stringify({ username: 'kevin', token: 'jwt-123' }), 200));

    const user = await register('kevin', 'Secret123!');
    expect(user).toEqual({ username: 'kevin', token: 'jwt-123' });
    expect(fetchMock).toHaveBeenCalledTimes(2);
  });

  it('maneja errores HTTP, JSON inválido y respuestas malformadas en login', async () => {
    fetchMock.mockResolvedValueOnce(mockResponse(JSON.stringify({ error: 'Credenciales inválidas' }), 401));
    await expect(login('kevin', 'bad')).rejects.toThrow('Credenciales inválidas');

    fetchMock.mockResolvedValueOnce(mockResponse('Fallo plano del servidor', 502));
    await expect(login('kevin', 'bad')).rejects.toThrow('Fallo plano del servidor');

    fetchMock.mockResolvedValueOnce(mockResponse('', 500));
    await expect(login('kevin', 'bad')).rejects.toThrow('La API respondió con el estado 500.');

    fetchMock.mockResolvedValueOnce(mockResponse(JSON.stringify({}), 400));
    await expect(login('kevin', 'bad')).rejects.toThrow('La API respondió con el estado 400.');

    fetchMock.mockResolvedValueOnce(mockResponse('no-json', 200));
    await expect(login('kevin', 'bad')).rejects.toThrow('La API devolvió una respuesta JSON inválida.');

    fetchMock.mockResolvedValueOnce(mockResponse('[]', 200));
    await expect(login('kevin', 'bad')).rejects.toThrow('La API devolvió una respuesta JSON inválida.');

    fetchMock.mockResolvedValueOnce(mockResponse(JSON.stringify({ username: 'kevin' }), 200));
    await expect(login('kevin', 'bad')).rejects.toThrow('La API de usuarios devolvió una respuesta de login inválida.');
  });

  it('consulta y valida la cuota de almacenamiento', async () => {
    fetchMock.mockResolvedValueOnce(
      mockResponse(
        JSON.stringify({
          username: 'kevin',
          max_quota_bytes: 104857600,
          used_bytes: 2048,
          available_bytes: 104855552,
        }),
      ),
    );

    const quota = await getStorageQuota('kevin');
    expect(quota.used_bytes).toBe(2048);

    fetchMock.mockResolvedValueOnce(
      mockResponse(
        JSON.stringify({
          username: 'otro',
          max_quota_bytes: 0,
          used_bytes: 0,
          available_bytes: 0,
        }),
      ),
    );
    await expect(getStorageQuota('kevin')).rejects.toThrow('La API de usuarios devolvió una respuesta de cuota inválida.');
  });

  it('obtiene el catálogo de videos y rechaza estructuras inválidas', async () => {
    const validCatalog = {
      page: 1,
      limit: 20,
      total: 1,
      total_pages: 1,
      videos: [
        {
          id: 'vid-1',
          titulo: 'Demo C++20',
          autor: 'kevin',
          duracion: 120,
          fecha_carga: '2026-11-30T00:00:00Z',
          tema: 'Programación',
          etiquetas: ['cpp', 'dash'],
          estado_acceso: 'público',
        },
      ],
    };

    fetchMock.mockResolvedValueOnce(mockResponse(JSON.stringify(validCatalog)));
    const page = await getVideos('kevin', 1, 20, 'fecha_carga', 'desc');
    expect(page.videos).toHaveLength(1);

    fetchMock.mockResolvedValueOnce(mockResponse(JSON.stringify({ ...validCatalog, videos: [{ id: 123 }] })));
    await expect(getVideos('kevin', 1, 20, 'titulo', 'asc')).rejects.toThrow(
      'La API de metadata devolvió una respuesta de catálogo inválida.',
    );
  });

  it('sube videos, gestiona metadata, elimina streams y construye URLs DASH', async () => {
    const file = new File(['video-bytes'], 'demo.mp4', { type: 'video/mp4' });

    fetchMock.mockResolvedValueOnce(mockResponse(JSON.stringify({ video_id: 'uuid-99' }), 201));
    const uploaded = await uploadVideo('kevin', file);
    expect(uploaded).toEqual({ videoId: 'uuid-99' });

    fetchMock.mockResolvedValueOnce(mockResponse(JSON.stringify({}), 201));
    await expect(uploadVideo('kevin', file)).rejects.toThrow(
      'La API de streaming devolvió una respuesta de carga inválida.',
    );

    const manifestUrl = getDashManifestUrl('kevin', 'uuid-99');
    expect(manifestUrl).toBe('http://localhost:18082/users/kevin/videos/uuid-99/dash/manifest.mpd');
    expect(extractVideoIdFromStreamUrl(manifestUrl)).toBe('uuid-99');
    expect(extractVideoIdFromStreamUrl(undefined)).toBeNull();
    expect(extractVideoIdFromStreamUrl('https://ejemplo.com/otro.mp4')).toBeNull();

    fetchMock.mockResolvedValueOnce(mockResponse(JSON.stringify({ status: 'success', id: 'meta-1' }), 201));
    await expect(
      createVideoMetadata({
        titulo: 'Demo',
        autor: 'kevin',
        duracion: 60,
        tema: 'Ingeniería',
        etiquetas: ['test'],
        estado_acceso: 'privado',
        url_stream: manifestUrl,
      }),
    ).resolves.toBeUndefined();

    fetchMock.mockResolvedValueOnce(mockResponse(JSON.stringify({ status: 'error' }), 200));
    await expect(
      createVideoMetadata({
        titulo: 'Demo',
        autor: 'kevin',
        duracion: 60,
        tema: 'Ingeniería',
        etiquetas: [],
        estado_acceso: 'público',
      }),
    ).rejects.toThrow('La API de metadata devolvió una respuesta de creación inválida.');

    fetchMock.mockResolvedValueOnce(mockResponse(JSON.stringify({ status: 'updated' }), 200));
    await expect(
      updateVideoMetadata({
        id: 'meta-1',
        titulo: 'Nuevo título',
        tema: 'Sistemas',
        estado_acceso: 'público',
        etiquetas: ['v2'],
      }),
    ).resolves.toBeUndefined();

    fetchMock.mockResolvedValueOnce(mockResponse(JSON.stringify({ status: 'deleted' }), 200));
    await expect(deleteVideoStream('kevin', 'uuid-99')).resolves.toBeUndefined();
    expect(fetchMock).toHaveBeenLastCalledWith(
      'http://localhost:18082/users/kevin/videos/uuid-99',
      { method: 'DELETE' },
    );

    fetchMock.mockResolvedValueOnce(mockResponse(JSON.stringify({ status: 'deleted' }), 200));
    await expect(deleteVideoMetadata('meta-1')).resolves.toBeUndefined();
  });
});