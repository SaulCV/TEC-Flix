import { cleanup, fireEvent, render, screen, waitFor } from '@testing-library/react';
import { afterEach, beforeEach, describe, expect, it, vi } from 'vitest';
import type { VideoMetadata } from './api';

const shakaMocks = vi.hoisted(() => {
  const installAll = vi.fn();
  const isBrowserSupported = vi.fn(() => true);
  const load = vi.fn(async () => undefined);
  const destroy = vi.fn(async () => undefined);
  let errorListener: (() => void) | null = null;

  const Player = Object.assign(
    vi.fn(function PlayerMock() {
      return {
        addEventListener: vi.fn((event: string, cb: () => void) => {
          if (event === 'error') errorListener = cb;
        }),
        load,
        destroy,
      };
    }),
    { isBrowserSupported },
  );

  return {
    installAll,
    isBrowserSupported,
    load,
    destroy,
    Player,
    triggerError: () => errorListener?.(),
    resetListener: () => {
      errorListener = null;
    },
  };
});

vi.mock('shaka-player', () => ({
  default: {
    polyfill: { installAll: shakaMocks.installAll },
    Player: shakaMocks.Player,
  },
}));

import PlayerModal from './PlayerModal';

const baseVideo: VideoMetadata = {
  id: 'vid-1',
  titulo: 'Arquitectura C++20',
  autor: 'kevin',
  duracion: 300,
  fecha_carga: '2026-11-30T00:00:00Z',
  tema: 'Software',
  etiquetas: ['cpp'],
  estado_acceso: 'público',
  url_stream: 'http://localhost:18082/users/kevin/videos/vid-1/dash/manifest.mpd',
};

describe('PlayerModal', () => {
  beforeEach(() => {
    vi.clearAllMocks();
    shakaMocks.resetListener();
    shakaMocks.isBrowserSupported.mockReturnValue(true);
    shakaMocks.load.mockResolvedValue(undefined);
    shakaMocks.destroy.mockResolvedValue(undefined);
  });

  afterEach(() => {
    cleanup();
  });

  it('carga el manifiesto MPEG-DASH y permite cerrar por botón, Escape y backdrop', async () => {
    const onClose = vi.fn();
    const { container } = render(<PlayerModal video={baseVideo} onClose={onClose} />);

    expect(screen.getByRole('status').textContent).toContain('Cargando video');

    await waitFor(() => {
      expect(shakaMocks.load).toHaveBeenCalledWith(baseVideo.url_stream);
      expect(screen.queryByRole('status')).toBeNull();
    });

    fireEvent.keyDown(window, { key: 'Escape' });
    expect(onClose).toHaveBeenCalledTimes(1);

    const overlay = container.querySelector('.player-overlay');
    if (overlay) fireEvent.click(overlay);
    expect(onClose).toHaveBeenCalledTimes(2);

    fireEvent.click(screen.getByRole('button', { name: 'Cerrar reproductor' }));
    expect(onClose).toHaveBeenCalledTimes(3);
  });

  it('muestra alerta cuando el video no tiene url_stream configurada', () => {
    render(<PlayerModal video={{ ...baseVideo, url_stream: '' }} onClose={vi.fn()} />);

    expect(screen.getByRole('alert').textContent).toBe(
      'Este video no tiene una URL de transmisión configurada.',
    );
    expect(shakaMocks.load).not.toHaveBeenCalled();
  });

  it('muestra error si el navegador no soporta MPEG-DASH', async () => {
    shakaMocks.isBrowserSupported.mockReturnValue(false);
    render(<PlayerModal video={baseVideo} onClose={vi.fn()} />);

    await waitFor(() => {
      expect(screen.getByRole('alert').textContent).toBe(
        'Este navegador no es compatible con la reproducción MPEG-DASH.',
      );
    });
  });

  it('maneja errores en tiempo de reproducción y fallos al destruir el player', async () => {
    const consoleErrorSpy = vi.spyOn(console, 'error').mockImplementation(() => undefined);
    shakaMocks.destroy.mockRejectedValueOnce(new Error('destroy failed'));

    const { unmount } = render(<PlayerModal video={baseVideo} onClose={vi.fn()} />);

    await waitFor(() => {
      expect(shakaMocks.load).toHaveBeenCalledTimes(1);
    });

    shakaMocks.triggerError();
    await waitFor(() => {
      expect(screen.getByRole('alert').textContent).toBe(
        'El reproductor encontró un error al recibir el flujo de video.',
      );
    });

    unmount();
    await waitFor(() => {
      expect(consoleErrorSpy).toHaveBeenCalled();
    });
    consoleErrorSpy.mockRestore();
  });

  it('muestra mensaje por defecto si load rechaza con un valor no Error', async () => {
    shakaMocks.load.mockRejectedValueOnce('fallo-desconocido');
    render(<PlayerModal video={baseVideo} onClose={vi.fn()} />);

    await waitFor(() => {
      expect(screen.getByRole('alert').textContent).toBe('No se pudo iniciar el reproductor.');
    });
  });
});