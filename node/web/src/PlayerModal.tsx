import { useEffect, useRef, useState } from 'react';
import type shaka from 'shaka-player';
import type { VideoMetadata } from './api';

const DEMO_STREAM_URL = import.meta.env.VITE_DEMO_STREAM_URL
  || 'https://storage.googleapis.com/shaka-demo-assets/angel-one/dash.mpd';

type PlayerModalProps = {
  video: VideoMetadata;
  onClose: () => void;
};

function PlayerModal({ video, onClose }: PlayerModalProps) {
  const videoElement = useRef<HTMLVideoElement>(null);
  const closeButton = useRef<HTMLButtonElement>(null);
  const [loading, setLoading] = useState(true);
  const [error, setError] = useState('');
  const streamUrl = video.url_stream?.trim() || DEMO_STREAM_URL;
  const usesDemoStream = !video.url_stream?.trim();

  useEffect(() => {
    const previouslyFocused = document.activeElement;
    const previousOverflow = document.body.style.overflow;
    closeButton.current?.focus();
    document.body.style.overflow = 'hidden';

    function handleKeyDown(event: KeyboardEvent) {
      if (event.key === 'Escape') onClose();
    }

    window.addEventListener('keydown', handleKeyDown);
    return () => {
      window.removeEventListener('keydown', handleKeyDown);
      document.body.style.overflow = previousOverflow;
      if (previouslyFocused instanceof HTMLElement) previouslyFocused.focus();
    };
  }, [onClose]);

  useEffect(() => {
    const element = videoElement.current;
    if (!element) return;

    let player: shaka.Player | null = null;
    let disposed = false;

    async function initializePlayer() {
      try {
        const shakaModule = await import('shaka-player');
        if (disposed) return;
        const shakaPlayer = shakaModule.default;
        shakaPlayer.polyfill.installAll();
        if (!shakaPlayer.Player.isBrowserSupported()) {
          throw new Error('Este navegador no es compatible con la reproducción MPEG-DASH.');
        }

        player = new shakaPlayer.Player(element);
        player.addEventListener('error', () => {
          if (!disposed) {
            setLoading(false);
            setError('El reproductor encontró un error al recibir el flujo de video.');
          }
        });
        await player.load(streamUrl);
        if (!disposed) setLoading(false);
      } catch (playerError) {
        if (!disposed) {
          setLoading(false);
          setError(playerError instanceof Error ? playerError.message : 'No se pudo iniciar el reproductor.');
        }
      }
    }

    void initializePlayer();
    return () => {
      disposed = true;
      if (player) {
        void player.destroy().catch((destroyError: unknown) => {
          console.error('No se pudo liberar el reproductor Shaka.', destroyError);
        });
      }
    };
  }, [streamUrl]);

  return (
    <div
      className="modal-overlay player-overlay"
      onClick={(event) => {
        if (event.target === event.currentTarget) onClose();
      }}
    >
      <section
        className="player-modal"
        role="dialog"
        aria-modal="true"
        aria-labelledby="player-dialog-title"
      >
        <div className="player-modal-header">
          <div>
            <p className="eyebrow">Reproduciendo</p>
            <h2 id="player-dialog-title">{video.titulo}</h2>
          </div>
          <button
            ref={closeButton}
            className="player-close-button"
            type="button"
            aria-label="Cerrar reproductor"
            onClick={onClose}
          >
            ×
          </button>
        </div>
        <video
          ref={videoElement}
          className="video-player"
          controls
          playsInline
          aria-label={`Reproductor de ${video.titulo}`}
        />
        <p className="player-source">
          Fuente: {usesDemoStream ? 'video de prueba público' : 'transmisión del video'}
        </p>
        {loading && <p className="player-status" role="status">Cargando video…</p>}
        {error && <p className="form-error player-error" role="alert">{error}</p>}
      </section>
    </div>
  );
}

export default PlayerModal;
