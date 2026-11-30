import { useCallback, useEffect, useState, type FormEvent } from 'react';
import {
  createVideoMetadata,
  deleteVideoMetadata,
  getDashManifestUrl,
  getStorageQuota,
  getVideos,
  uploadVideo,
  updateVideoMetadata,
  extractVideoIdFromStreamUrl,
  deleteVideoStream,
  type AuthenticatedUser,
  type StorageQuota,
  type VideoMetadata,
} from './api';
import PlayerModal from './PlayerModal';

type SortField = 'titulo' | 'autor' | 'fecha_carga';
type SortOrder = 'asc' | 'desc';

type CatalogProps = {
  user: AuthenticatedUser;
  onLogout: () => void;
};

const thumbnailColors = ['#3157d5', '#d46b35', '#7c45b8', '#148a7a', '#267293'];

function Catalog({ user, onLogout }: CatalogProps) {
  const [videos, setVideos] = useState<VideoMetadata[]>([]);
  const [totalVideos, setTotalVideos] = useState(0);
  const [totalPages, setTotalPages] = useState(1);
  const [sortBy, setSortBy] = useState<SortField>('fecha_carga');
  const [sortOrder, setSortOrder] = useState<SortOrder>('desc');
  const [page, setPage] = useState(1);
  const [pageSize, setPageSize] = useState(20);
  const [loading, setLoading] = useState(true);
  const [error, setError] = useState('');
  const [deleteError, setDeleteError] = useState('');
  const [refreshVersion, setRefreshVersion] = useState(0);
  const [quotaRefreshVersion, setQuotaRefreshVersion] = useState(0);
  const [quota, setQuota] = useState<StorageQuota | null>(null);
  const [quotaLoading, setQuotaLoading] = useState(true);
  const [quotaError, setQuotaError] = useState('');
  const [mutating, setMutating] = useState(false);
  const [editingVideoId, setEditingVideoId] = useState<string | null>(null);
  const [deletingVideo, setDeletingVideo] = useState<VideoMetadata | null>(null);
  const [playingVideo, setPlayingVideo] = useState<VideoMetadata | null>(null);
  const [uploadOpen, setUploadOpen] = useState(false);

  useEffect(() => {
    const controller = new AbortController();
    setLoading(true);
    setError('');

    getVideos(user.username, page, pageSize, sortBy, sortOrder, controller.signal)
      .then((result) => {
        setVideos(result.videos);
        setTotalVideos(result.total);
        setTotalPages(Math.max(1, result.total_pages));
        if (page > result.total_pages) setPage(Math.max(1, result.total_pages));
      })
      .catch((requestError: unknown) => {
        if (!controller.signal.aborted) {
          setVideos([]);
          setTotalVideos(0);
          setTotalPages(1);
          setError(requestError instanceof Error ? requestError.message : 'No se pudo cargar el catálogo.');
        }
      })
      .finally(() => {
        if (!controller.signal.aborted) setLoading(false);
      });

    return () => controller.abort();
  }, [user.username, page, pageSize, sortBy, sortOrder, refreshVersion]);

  useEffect(() => {
    const controller = new AbortController();
    setQuotaLoading(true);
    setQuotaError('');

    getStorageQuota(user.username, controller.signal)
      .then(setQuota)
      .catch((requestError: unknown) => {
        if (!controller.signal.aborted) {
          setQuota(null);
          setQuotaError(requestError instanceof Error ? requestError.message : 'No se pudo consultar el almacenamiento.');
        }
      })
      .finally(() => {
        if (!controller.signal.aborted) setQuotaLoading(false);
      });

    return () => controller.abort();
  }, [user.username, quotaRefreshVersion]);

  const currentPage = page;
  const visibleVideos = videos;
  const editingVideo = videos.find((video) => video.id === editingVideoId) ?? null;
  const closePlayer = useCallback(() => setPlayingVideo(null), []);

  function changePageSize(value: number) {
    setPageSize(value);
    setPage(1);
  }

  async function updateVideo(updatedVideo: VideoMetadata) {
    setMutating(true);
    try {
      await updateVideoMetadata(updatedVideo);
      setEditingVideoId(null);
      setRefreshVersion((version) => version + 1);
    } finally {
      setMutating(false);
    }
  }

async function deleteVideo() {
  if (!deletingVideo) return;

  setMutating(true);
  setDeleteError('');
  try {
    const streamVideoId = extractVideoIdFromStreamUrl(deletingVideo.url_stream);
    if (streamVideoId) {
      await deleteVideoStream(user.username, streamVideoId);
    }
    await deleteVideoMetadata(deletingVideo.id);
    setDeletingVideo(null);
    setRefreshVersion((version) => version + 1);
    setQuotaRefreshVersion((version) => version + 1);
  } catch (requestError) {
    setDeleteError(requestError instanceof Error ? requestError.message : 'No se pudo eliminar el video.');
  } finally {
    setMutating(false);
  }
}

  return (
    <main className="catalog-page">
      <header className="catalog-header">
        <div className="catalog-brand"><div className="brand-mark small">TF</div><span>TEC<span>-Flix</span></span></div>
        <div className="user-menu"><span>Hola, {user.username}</span><button className="text-button" type="button" onClick={onLogout}>Cerrar sesión</button></div>
      </header>
      <section className="catalog-content">
        <div className="catalog-intro">
          <div><p className="eyebrow">Catálogo</p><h1>Encuentra algo que te inspire</h1><p className="subtitle">Explora videos públicos de la comunidad TEC y gestiona tus publicaciones.</p></div>
          <div className="catalog-controls">
            <label className="sort-control">Ordenar por
              <select className="sort-select" value={sortBy} onChange={(event) => { setSortBy(event.target.value as SortField); setPage(1); }}>
                <option value="titulo">Título</option>
                <option value="autor">Autor</option>
                <option value="fecha_carga">Fecha de carga</option>
              </select>
            </label>
            <button
              className="sort-direction-button"
              type="button"
              aria-label={`Cambiar a orden ${sortOrder === 'asc' ? 'descendente' : 'ascendente'}`}
              onClick={() => { setSortOrder((currentOrder) => currentOrder === 'asc' ? 'desc' : 'asc'); setPage(1); }}
            >
              {sortOrder === 'asc' ? 'Ascendente ↑' : 'Descendente ↓'}
            </button>
            <button className="primary-button upload-video-button" type="button" onClick={() => setUploadOpen(true)}>
              Subir video
            </button>
          </div>
        </div>
        <section className="storage-card" aria-labelledby="storage-title">
          <div className="storage-heading">
            <div>
              <p className="eyebrow">Tu perfil</p>
              <h2 id="storage-title">Almacenamiento</h2>
            </div>
            {quota && <span className="storage-limit">Límite: {formatStorage(quota.max_quota_bytes)}</span>}
          </div>
          {quotaLoading ? (
            <p className="storage-status" role="status">Consultando espacio…</p>
          ) : quotaError ? (
            <div>
              <p className="form-error" role="alert">{quotaError}</p>
              <button className="secondary-button" type="button" onClick={() => setQuotaRefreshVersion((version) => version + 1)}>Reintentar</button>
            </div>
          ) : quota ? (
            <>
              <div className="storage-values">
                <span><strong>Usado:</strong> {formatStorage(quota.used_bytes)}</span>
                <span><strong>Disponible:</strong> {formatStorage(quota.available_bytes)}</span>
              </div>
              <div
                className="storage-meter"
                role="progressbar"
                aria-label="Espacio de almacenamiento utilizado"
                aria-valuemin={0}
                aria-valuemax={quota.max_quota_bytes}
                aria-valuenow={quota.used_bytes}
              >
                <span style={{ width: `${Math.min(100, (quota.used_bytes / quota.max_quota_bytes) * 100)}%` }} />
              </div>
            </>
          ) : null}
        </section>
        <div className="catalog-summary" aria-live="polite">
          <span>{totalVideos} videos</span>
          <span>{videos.filter((video) => video.autor === user.username).length} propios en esta página</span>
        </div>
        {error && (
          <div>
            <p className="form-error" role="alert">{error}</p>
            <button className="secondary-button" type="button" onClick={() => setRefreshVersion((version) => version + 1)}>Reintentar</button>
          </div>
        )}
        {loading ? (
          <p className="empty-catalog" role="status">Cargando catálogo…</p>
        ) : visibleVideos.length > 0 ? (
          <div className="video-list" data-testid="video-list">
            {visibleVideos.map((video, index) => {
              const isOwner = video.autor === user.username;
              return (
                <article className="video-card" key={video.id}>
                  <div className="video-thumbnail" style={{ backgroundColor: thumbnailColors[index % thumbnailColors.length] }}>
                    <button
                      className="play-video-button"
                      type="button"
                      aria-label={`Reproducir ${video.titulo}`}
                      onClick={() => setPlayingVideo(video)}
                    >
                      <span aria-hidden="true">▶</span>
                    </button>
                  </div>
                  <div className="video-info">
                    <p className="video-category">{video.tema}</p>
                    <h2 className="video-title">{video.titulo}</h2>
                    <p className="video-author">{video.autor}</p>
                    <p className="video-metadata">
                      <time className="video-upload-date" dateTime={video.fecha_carga}>{new Date(video.fecha_carga).toLocaleDateString('es-CR')}</time>
                      <span className={`access-badge ${video.estado_acceso === 'privado' ? 'private' : ''}`}>{video.estado_acceso}</span>
                    </p>
                    <ul className="video-tags" aria-label="Etiquetas">
                      {video.etiquetas.map((tag) => <li key={tag}>{tag}</li>)}
                    </ul>
                    {isOwner && (
                      <div className="video-actions">
                        <button className="secondary-button edit-video-button" type="button" aria-label={`Editar ${video.titulo}`} onClick={() => setEditingVideoId(video.id)}>Editar metadata</button>
                        <button className="danger-text-button delete-video-button" type="button" aria-label={`Eliminar ${video.titulo}`} onClick={() => { setDeleteError(''); setDeletingVideo(video); }}>Eliminar</button>
                      </div>
                    )}
                  </div>
                </article>
              );
            })}
          </div>
        ) : !error ? (
          <p className="empty-catalog">No hay videos que mostrar en esta página.</p>
        ) : null}
        <nav className="pagination" aria-label="Paginación">
          <label className="page-size-control">Videos por página
            <select aria-label="Videos por página" value={pageSize} onChange={(event) => changePageSize(Number(event.target.value))}>
              <option value={5}>5</option>
              <option value={10}>10</option>
              <option value={20}>20</option>
            </select>
          </label>
          <div className="page-navigation">
            <button className="page-button" type="button" aria-label="Página anterior" disabled={loading || currentPage === 1} onClick={() => setPage(currentPage - 1)}>←</button>
            {Array.from({ length: totalPages }, (_, index) => index + 1).map((pageNumber) => (
              <button
                className={`page-button ${currentPage === pageNumber ? 'active' : ''}`}
                type="button"
                key={pageNumber}
                aria-label={`Página ${pageNumber}`}
                aria-current={currentPage === pageNumber ? 'page' : undefined}
                disabled={loading}
                onClick={() => setPage(pageNumber)}
              >
                {pageNumber}
              </button>
            ))}
            <button className="page-button" type="button" aria-label="Página siguiente" disabled={loading || currentPage === totalPages} onClick={() => setPage(currentPage + 1)}>→</button>
          </div>
          <span className="page-count">Página {currentPage} de {totalPages}</span>
        </nav>
      </section>
      {editingVideo && editingVideo.autor === user.username && (
        <MetadataEditor
          video={editingVideo}
          onClose={() => setEditingVideoId(null)}
          onSave={updateVideo}
          saving={mutating}
        />
      )}
      {uploadOpen && (
        <VideoUploadModal
          user={user}
          onClose={() => setUploadOpen(false)}
          onUploaded={() => {
            setUploadOpen(false);
            setPage(1);
            setRefreshVersion((version) => version + 1);
            setQuotaRefreshVersion((version) => version + 1);
          }}
        />
      )}
      {deletingVideo && deletingVideo.autor === user.username && (
        <div className="modal-overlay">
          <section className="metadata-modal confirm-modal" role="dialog" aria-modal="true" aria-labelledby="delete-dialog-title">
            <p className="eyebrow">Eliminar publicación</p>
            <h2 id="delete-dialog-title">¿Eliminar este video?</h2>
            <p>Se eliminará <strong>{deletingVideo.titulo}</strong> del catálogo. Esta acción no se puede deshacer.</p>
            {deleteError && <p className="form-error" role="alert">{deleteError}</p>}
            <div className="modal-actions">
              <button className="secondary-button" type="button" disabled={mutating} onClick={() => { setDeletingVideo(null); setDeleteError(''); }}>Cancelar</button>
              <button className="danger-button" type="button" disabled={mutating} onClick={() => void deleteVideo()}>{mutating ? 'Eliminando…' : 'Confirmar eliminación'}</button>
            </div>
          </section>
        </div>
      )}
      {playingVideo && <PlayerModal video={playingVideo} onClose={closePlayer} />}
    </main>
  );
}

function formatStorage(bytes: number): string {
  const units = [
    { size: 1024 ** 3, label: 'GB' },
    { size: 1024 ** 2, label: 'MB' },
    { size: 1024, label: 'KB' },
  ];
  const unit = units.find(({ size }) => bytes >= size);
  if (!unit) return `${bytes} B`;
  return `${new Intl.NumberFormat('es-CR', { maximumFractionDigits: 2 }).format(bytes / unit.size)} ${unit.label}`;
}

function VideoUploadModal({
  user,
  onClose,
  onUploaded,
}: {
  user: AuthenticatedUser;
  onClose: () => void;
  onUploaded: () => void;
}) {
  const [file, setFile] = useState<File | null>(null);
  const [title, setTitle] = useState('');
  const [duration, setDuration] = useState('');
  const [theme, setTheme] = useState('');
  const [access, setAccess] = useState<VideoMetadata['estado_acceso']>('público');
  const [tags, setTags] = useState('');
  const [error, setError] = useState('');
  const [submitting, setSubmitting] = useState(false);

  async function submit(event: FormEvent<HTMLFormElement>) {
    event.preventDefault();
    const normalizedTitle = title.trim();
    const normalizedTheme = theme.trim();
    const durationSeconds = Number(duration);

    if (!file || file.size === 0) {
      setError('Selecciona un archivo de video que no esté vacío.');
      return;
    }
    if (!normalizedTitle || !normalizedTheme || !Number.isSafeInteger(durationSeconds) || durationSeconds <= 0) {
      setError('Completa el título, el tema y una duración válida en segundos.');
      return;
    }

    setError('');
    setSubmitting(true);
    try {
      const uploaded = await uploadVideo(user.username, file);
      try {
        await createVideoMetadata({
          titulo: normalizedTitle,
          autor: user.username,
          duracion: durationSeconds,
          tema: normalizedTheme,
          etiquetas: tags.split(',').map((tag) => tag.trim()).filter(Boolean),
          estado_acceso: access,
          url_stream: getDashManifestUrl(user.username, uploaded.videoId),
        });
      } catch (metadataError) {
        const detail = metadataError instanceof Error ? metadataError.message : 'Error desconocido.';
        setError(`El archivo quedó almacenado (ID ${uploaded.videoId}), pero no se pudo confirmar su registro en el catálogo: ${detail}`);
        return;
      }
      onUploaded();
    } catch (uploadError) {
      setError(uploadError instanceof Error ? uploadError.message : 'No se pudo cargar el video.');
    } finally {
      setSubmitting(false);
    }
  }

  return (
    <div className="modal-overlay">
      <section className="metadata-modal upload-modal" role="dialog" aria-modal="true" aria-labelledby="upload-dialog-title">
        <p className="eyebrow">Publica en TEC-Flix</p>
        <h2 id="upload-dialog-title">Subir video</h2>
        <p className="modal-description">Completa los datos del video y selecciona el archivo que se enviará al servicio de streaming.</p>
        <form className="metadata-form" onSubmit={(event) => void submit(event)}>
          <label htmlFor="upload-file">Archivo de video</label>
          <input
            id="upload-file"
            type="file"
            accept=".mp4,.webm,.mov,.mkv,video/mp4,video/webm,video/quicktime,video/x-matroska"
            onChange={(event) => setFile(event.target.files?.[0] ?? null)}
            required
          />
          <label htmlFor="upload-title">Título</label>
          <input id="upload-title" value={title} onChange={(event) => setTitle(event.target.value)} required />
          <label htmlFor="upload-duration">Duración <span>(segundos)</span></label>
          <input id="upload-duration" type="number" min="1" step="1" value={duration} onChange={(event) => setDuration(event.target.value)} required />
          <label htmlFor="upload-theme">Tema</label>
          <input id="upload-theme" value={theme} onChange={(event) => setTheme(event.target.value)} required />
          <label htmlFor="upload-access">Visibilidad</label>
          <select id="upload-access" value={access} onChange={(event) => setAccess(event.target.value as VideoMetadata['estado_acceso'])}>
            <option value="público">Público</option>
            <option value="privado">Privado</option>
          </select>
          <label htmlFor="upload-tags">Etiquetas <span>(separadas por comas)</span></label>
          <input id="upload-tags" value={tags} onChange={(event) => setTags(event.target.value)} />
          <p className="upload-note">La carga guarda el original. Podrá reproducirse cuando el servidor haya publicado sus archivos MPEG-DASH.</p>
          {error && <p className="form-error" role="alert">{error}</p>}
          <div className="modal-actions">
            <button className="secondary-button" type="button" disabled={submitting} onClick={onClose}>Cancelar</button>
            <button className="primary-button" type="submit" disabled={submitting}>{submitting ? 'Subiendo video…' : 'Subir video'}</button>
          </div>
        </form>
      </section>
    </div>
  );
}

function MetadataEditor({
  video,
  onClose,
  onSave,
  saving,
}: {
  video: VideoMetadata;
  onClose: () => void;
  onSave: (video: VideoMetadata) => Promise<void>;
  saving: boolean;
}) {
  const [title, setTitle] = useState(video.titulo);
  const [theme, setTheme] = useState(video.tema);
  const [access, setAccess] = useState<VideoMetadata['estado_acceso']>(video.estado_acceso);
  const [tags, setTags] = useState(video.etiquetas.join(', '));
  const [error, setError] = useState('');

  async function submit(event: FormEvent<HTMLFormElement>) {
    event.preventDefault();
    const normalizedTitle = title.trim();
    const normalizedTheme = theme.trim();
    if (!normalizedTitle || !normalizedTheme) {
      setError('El título y el tema no pueden estar vacíos.');
      return;
    }

    setError('');
    try {
      await onSave({
        ...video,
        titulo: normalizedTitle,
        tema: normalizedTheme,
        estado_acceso: access,
        etiquetas: tags.split(',').map((tag) => tag.trim()).filter(Boolean),
      });
    } catch (requestError) {
      setError(requestError instanceof Error ? requestError.message : 'No se pudo actualizar el video.');
    }
  }

  return (
    <div className="modal-overlay">
      <section className="metadata-modal" role="dialog" aria-modal="true" aria-labelledby="metadata-dialog-title">
        <p className="eyebrow">Gestión de metadata</p>
        <h2 id="metadata-dialog-title">Editar video</h2>
        <p className="modal-description">Actualiza los datos de <strong>{video.titulo}</strong>.</p>
        <form className="metadata-form" onSubmit={(event) => void submit(event)}>
          <label htmlFor="metadata-title">Título</label>
          <input id="metadata-title" value={title} onChange={(event) => setTitle(event.target.value)} required />
          <label htmlFor="metadata-theme">Tema</label>
          <input id="metadata-theme" value={theme} onChange={(event) => setTheme(event.target.value)} required />
          <label htmlFor="metadata-access">Visibilidad</label>
          <select id="metadata-access" value={access} onChange={(event) => setAccess(event.target.value as VideoMetadata['estado_acceso'])}>
            <option value="público">Público</option>
            <option value="privado">Privado</option>
          </select>
          <label htmlFor="metadata-tags">Etiquetas <span>(separadas por comas)</span></label>
          <input id="metadata-tags" value={tags} onChange={(event) => setTags(event.target.value)} />
          {error && <p className="form-error" role="alert">{error}</p>}
          <div className="modal-actions">
            <button className="secondary-button" type="button" disabled={saving} onClick={onClose}>Cancelar</button>
            <button className="primary-button" type="submit" disabled={saving}>{saving ? 'Guardando…' : 'Guardar cambios'}</button>
          </div>
        </form>
      </section>
    </div>
  );
}

export default Catalog;
