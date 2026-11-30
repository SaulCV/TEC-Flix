import { cleanup, fireEvent, render, screen, waitFor, within } from '@testing-library/react';
import { afterEach, beforeEach, describe, expect, it, vi } from 'vitest';
import Catalog from './Catalog';
import * as api from './api';
import type { VideoMetadata } from './api';

vi.mock('./PlayerModal', () => ({
  default: ({ video, onClose }: { video: VideoMetadata; onClose: () => void }) => (
    <div data-testid="player-modal">
      <span>Reproduciendo {video.titulo}</span>
      <button type="button" onClick={onClose}>
        Cerrar modal
      </button>
    </div>
  ),
}));

const sampleVideos: VideoMetadata[] = [
  {
    id: 'vid-1',
    titulo: 'Microservicios C++20',
    autor: 'kevin',
    duracion: 600,
    fecha_carga: '2026-11-30T01:00:00Z',
    tema: 'Backend',
    etiquetas: ['cpp', 'crow'],
    estado_acceso: 'público',
    url_stream: 'http://localhost:18082/users/kevin/videos/vid-1/dash/manifest.mpd',
  },
  {
    id: 'vid-2',
    titulo: 'Borrador Privado',
    autor: 'kevin',
    duracion: 180,
    fecha_carga: '2026-11-29T12:00:00Z',
    tema: 'Pruebas',
    etiquetas: ['privado'],
    estado_acceso: 'privado',
  },
  {
    id: 'vid-3',
    titulo: 'Pipelines CI/CD',
    autor: 'saul',
    duracion: 420,
    fecha_carga: '2026-11-28T10:00:00Z',
    tema: 'DevOps',
    etiquetas: ['github'],
    estado_acceso: 'público',
  },
];

describe('Catalog', () => {
  beforeEach(() => {
    vi.restoreAllMocks();
    vi.spyOn(api, 'getStorageQuota').mockResolvedValue({
      username: 'kevin',
      max_quota_bytes: 1024 * 1024 * 100,
      used_bytes: 1024 * 1024 * 10,
      available_bytes: 1024 * 1024 * 90,
    });
    vi.spyOn(api, 'getVideos').mockResolvedValue({
      page: 1,
      limit: 20,
      total: 3,
      total_pages: 2,
      videos: sampleVideos,
    });
  });

  afterEach(() => {
    cleanup();
  });

  it('renderiza catálogo, cuota, controles de ordenamiento, paginación y reproductor', async () => {
    const onLogout = vi.fn();
    render(<Catalog user={{ username: 'kevin', token: 'tok' }} onLogout={onLogout} />);

    await waitFor(() => {
      expect(screen.getByText('Microservicios C++20')).toBeTruthy();
      expect(screen.getByText('3 videos')).toBeTruthy();
      expect(screen.getByText('2 propios en esta página')).toBeTruthy();
    });

    fireEvent.change(screen.getByLabelText('Ordenar por'), { target: { value: 'titulo' } });
    await waitFor(() => expect(screen.getByText('Microservicios C++20')).toBeTruthy());

    fireEvent.click(screen.getByRole('button', { name: 'Cambiar a orden ascendente' }));
    await waitFor(() => expect(screen.getByText('Microservicios C++20')).toBeTruthy());
    expect(api.getVideos).toHaveBeenLastCalledWith('kevin', 1, 20, 'titulo', 'asc', expect.any(AbortSignal));

    fireEvent.click(screen.getByRole('button', { name: 'Página siguiente' }));
    await waitFor(() => expect(screen.getByText('Microservicios C++20')).toBeTruthy());
    expect(api.getVideos).toHaveBeenLastCalledWith('kevin', 2, 20, 'titulo', 'asc', expect.any(AbortSignal));

    fireEvent.change(screen.getByLabelText('Videos por página'), { target: { value: '10' } });
    await waitFor(() => expect(screen.getByText('Microservicios C++20')).toBeTruthy());
    expect(api.getVideos).toHaveBeenLastCalledWith('kevin', 1, 10, 'titulo', 'asc', expect.any(AbortSignal));

    fireEvent.click(screen.getByRole('button', { name: 'Reproducir Microservicios C++20' }));
    expect(screen.getByTestId('player-modal')).toBeTruthy();
    fireEvent.click(screen.getByRole('button', { name: 'Cerrar modal' }));
    expect(screen.queryByTestId('player-modal')).toBeNull();

    fireEvent.click(screen.getByRole('button', { name: 'Cerrar sesión' }));
    expect(onLogout).toHaveBeenCalledTimes(1);
  });

  it('permite editar metadata y eliminar un video propio', async () => {
    vi.spyOn(api, 'updateVideoMetadata').mockResolvedValueOnce(undefined);
    vi.spyOn(api, 'deleteVideoStream').mockResolvedValue(undefined);
    vi.spyOn(api, 'deleteVideoMetadata')
      .mockRejectedValueOnce(new Error('No se pudo borrar'))
      .mockResolvedValueOnce(undefined);

    render(<Catalog user={{ username: 'kevin', token: 'tok' }} onLogout={vi.fn()} />);
    await waitFor(() => expect(screen.getByText('Microservicios C++20')).toBeTruthy());

    // Editar metadata con validación y guardado exitoso
    fireEvent.click(screen.getByRole('button', { name: 'Editar Microservicios C++20' }));
    const editDialog = screen.getByRole('dialog');
    const editForm = editDialog.querySelector('form')!;

    fireEvent.change(within(editDialog).getByLabelText('Título'), { target: { value: '   ' } });
    fireEvent.submit(editForm);
    expect(within(editDialog).getByRole('alert').textContent).toBe('El título y el tema no pueden estar vacíos.');

    fireEvent.change(within(editDialog).getByLabelText('Título'), { target: { value: 'Microservicios C++20 V2' } });
    fireEvent.change(within(editDialog).getByLabelText('Tema'), { target: { value: 'Arquitectura' } });
    fireEvent.submit(editForm);

    await waitFor(() => {
      expect(api.updateVideoMetadata).toHaveBeenCalledWith(
        expect.objectContaining({
          id: 'vid-1',
          titulo: 'Microservicios C++20 V2',
          tema: 'Arquitectura',
          estado_acceso: 'público',
          etiquetas: ['cpp', 'crow'],
        }),
      );
    });

    await waitFor(() => {
      expect(screen.getByRole('button', { name: 'Eliminar Microservicios C++20' })).toBeTruthy();
    });

    // Eliminar video con url_stream: libera stream, metadata y refresca cuota
    fireEvent.click(screen.getByRole('button', { name: 'Eliminar Microservicios C++20' }));
    const deleteDialog = screen.getByRole('dialog');
    fireEvent.click(within(deleteDialog).getByRole('button', { name: 'Confirmar eliminación' }));

    await waitFor(() => {
      expect(within(deleteDialog).getByRole('alert').textContent).toBe('No se pudo borrar');
    });

    fireEvent.click(within(deleteDialog).getByRole('button', { name: 'Confirmar eliminación' }));
    await waitFor(() => {
      expect(api.deleteVideoStream).toHaveBeenCalledWith('kevin', 'vid-1');
      expect(api.deleteVideoMetadata).toHaveBeenCalledWith('vid-1');
      expect(api.getStorageQuota).toHaveBeenCalledTimes(2);
    });
  });

  it('gestiona el modal de subida de videos y sus validaciones', async () => {
    vi.spyOn(api, 'uploadVideo').mockResolvedValueOnce({ videoId: 'new-uuid-1' });
    vi.spyOn(api, 'createVideoMetadata').mockResolvedValueOnce(undefined);

    render(<Catalog user={{ username: 'kevin', token: 'tok' }} onLogout={vi.fn()} />);
    await waitFor(() => expect(screen.getByText('Microservicios C++20')).toBeTruthy());

    fireEvent.click(screen.getByRole('button', { name: 'Subir video' }));
    const uploadDialog = screen.getByRole('dialog');
    const uploadForm = uploadDialog.querySelector('form')!;

    // Validación de archivo vacío
    const emptyFile = new File([], 'vacio.mp4', { type: 'video/mp4' });
    fireEvent.change(within(uploadDialog).getByLabelText('Archivo de video'), { target: { files: [emptyFile] } });
    fireEvent.change(within(uploadDialog).getByLabelText('Título'), { target: { value: 'Nuevo Video' } });
    fireEvent.change(within(uploadDialog).getByLabelText(/Duración/), { target: { value: '90' } });
    fireEvent.change(within(uploadDialog).getByLabelText('Tema'), { target: { value: 'Demo' } });
    fireEvent.submit(uploadForm);

    expect(within(uploadDialog).getByRole('alert').textContent).toBe(
      'Selecciona un archivo de video que no esté vacío.',
    );

    // Subida válida
    const validFile = new File(['mp4-data'], 'demo.mp4', { type: 'video/mp4' });
    fireEvent.change(within(uploadDialog).getByLabelText('Archivo de video'), { target: { files: [validFile] } });
    fireEvent.change(within(uploadDialog).getByLabelText(/Etiquetas/), { target: { value: 'dash, tecflix' } });
    fireEvent.submit(uploadForm);

    await waitFor(() => {
      expect(api.uploadVideo).toHaveBeenCalledWith('kevin', validFile);
      expect(api.createVideoMetadata).toHaveBeenCalledWith({
        titulo: 'Nuevo Video',
        autor: 'kevin',
        duracion: 90,
        tema: 'Demo',
        etiquetas: ['dash', 'tecflix'],
        estado_acceso: 'público',
        url_stream: 'http://localhost:18082/users/kevin/videos/new-uuid-1/dash/manifest.mpd',
      });
    });
  });

  it('maneja errores de carga de catálogo, cuota y fallo parcial al registrar metadata', async () => {
    vi.spyOn(api, 'getVideos').mockRejectedValueOnce(new Error('Metadata caída'));
    vi.spyOn(api, 'getStorageQuota').mockRejectedValueOnce(new Error('Users caída'));

    render(<Catalog user={{ username: 'kevin', token: 'tok' }} onLogout={vi.fn()} />);

    await waitFor(() => {
      const alerts = screen.getAllByRole('alert');
      expect(alerts.some((a: HTMLElement) => a.textContent === 'Metadata caída')).toBe(true);
      expect(alerts.some((a: HTMLElement) => a.textContent === 'Users caída')).toBe(true);
    });

    // Reintentar cuota y catálogo
    vi.spyOn(api, 'getStorageQuota').mockResolvedValueOnce({
      username: 'kevin',
      max_quota_bytes: 1024,
      used_bytes: 512,
      available_bytes: 512,
    });
    vi.spyOn(api, 'getVideos').mockResolvedValueOnce({
      page: 1,
      limit: 20,
      total: 0,
      total_pages: 1,
      videos: [],
    });

    const retryButtons = screen.getAllByRole('button', { name: 'Reintentar' });
    fireEvent.click(retryButtons[0]);
    fireEvent.click(retryButtons[1]);

    await waitFor(() => {
      expect(screen.getByText('No hay videos que mostrar en esta página.')).toBeTruthy();
    });

    // Fallo en createVideoMetadata tras uploadVideo exitoso
    vi.spyOn(api, 'uploadVideo').mockResolvedValueOnce({ videoId: 'orphan-id' });
    vi.spyOn(api, 'createVideoMetadata').mockRejectedValueOnce(new Error('DB timeout'));

    fireEvent.click(screen.getByRole('button', { name: 'Subir video' }));
    const uploadDialog = screen.getByRole('dialog');
    const uploadForm = uploadDialog.querySelector('form')!;
    const validFile = new File(['mp4-data'], 'demo.mp4', { type: 'video/mp4' });

    fireEvent.change(within(uploadDialog).getByLabelText('Archivo de video'), { target: { files: [validFile] } });
    fireEvent.change(within(uploadDialog).getByLabelText('Título'), { target: { value: 'Video Huérfano' } });
    fireEvent.change(within(uploadDialog).getByLabelText(/Duración/), { target: { value: '45' } });
    fireEvent.change(within(uploadDialog).getByLabelText('Tema'), { target: { value: 'Test' } });
    fireEvent.submit(uploadForm);

    await waitFor(() => {
      expect(within(uploadDialog).getByRole('alert').textContent).toContain(
        'El archivo quedó almacenado (ID orphan-id)',
      );
    });
  });
});