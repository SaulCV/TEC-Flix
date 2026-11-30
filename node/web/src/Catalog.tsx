import { useMemo, useState, type FormEvent } from 'react';
import type { MockUser } from './userMocks';
import { catalogMocks, type CatalogVideo } from './catalogMocks';

type SortField = 'titulo' | 'autor' | 'fecha_carga';
type SortOrder = 'asc' | 'desc';

type CatalogProps = {
  user: MockUser;
  onLogout: () => void;
};

function Catalog({ user, onLogout }: CatalogProps) {
  const [videos, setVideos] = useState(() =>
    catalogMocks.map((video) => ({ ...video, etiquetas: [...video.etiquetas] })),
  );
  const [sortBy, setSortBy] = useState<SortField>('fecha_carga');
  const [sortOrder, setSortOrder] = useState<SortOrder>('desc');
  const [page, setPage] = useState(1);
  const [pageSize, setPageSize] = useState(20);
  const [editingVideoId, setEditingVideoId] = useState<string | null>(null);
  const [deletingVideo, setDeletingVideo] = useState<CatalogVideo | null>(null);

  const orderedVideos = useMemo(() => {
    const direction = sortOrder === 'asc' ? 1 : -1;
    return [...videos].sort((a, b) => {
      if (sortBy === 'fecha_carga') {
        return (Date.parse(a.fecha_carga) - Date.parse(b.fecha_carga)) * direction;
      }
      return a[sortBy].localeCompare(b[sortBy], 'es') * direction;
    });
  }, [sortBy, sortOrder, videos]);

  const totalPages = Math.max(1, Math.ceil(orderedVideos.length / pageSize));
  const currentPage = Math.min(page, totalPages);
  const visibleVideos = orderedVideos.slice((currentPage - 1) * pageSize, currentPage * pageSize);
  const editingVideo = videos.find((video) => video.id === editingVideoId) ?? null;

  function changePageSize(value: number) {
    setPageSize(value);
    setPage(1);
  }

  function updateVideo(updatedVideo: CatalogVideo) {
    setVideos((currentVideos) =>
      currentVideos.map((video) => (video.id === updatedVideo.id ? updatedVideo : video)),
    );
    setEditingVideoId(null);
  }

  function deleteVideo() {
    if (!deletingVideo) return;

    const remainingPages = Math.max(1, Math.ceil((videos.length - 1) / pageSize));
    setVideos((currentVideos) => currentVideos.filter((video) => video.id !== deletingVideo.id));
    setPage((currentPageNumber) => Math.min(currentPageNumber, remainingPages));
    setDeletingVideo(null);
  }

  return (
    <main className="catalog-page">
      <header className="catalog-header">
        <div className="catalog-brand"><div className="brand-mark small">TF</div><span>TEC<span>-Flix</span></span></div>
        <div className="user-menu"><span>Hola, {user.name}</span><button className="text-button" type="button" onClick={onLogout}>Cerrar sesión</button></div>
      </header>
      <section className="catalog-content">
        <div className="catalog-intro">
          <div><p className="eyebrow">Catálogo</p><h1>Encuentra algo que te inspire</h1><p className="subtitle">Explora videos públicos de la comunidad TEC y gestiona tus publicaciones.</p></div>
          <div className="catalog-controls">
            <label className="sort-control">Ordenar por
              <select className="sort-select" value={sortBy} onChange={(event) => setSortBy(event.target.value as SortField)}>
                <option value="titulo">Título</option>
                <option value="autor">Autor</option>
                <option value="fecha_carga">Fecha de carga</option>
              </select>
            </label>
            <button
              className="sort-direction-button"
              type="button"
              aria-label={`Cambiar a orden ${sortOrder === 'asc' ? 'descendente' : 'ascendente'}`}
              onClick={() => setSortOrder((currentOrder) => currentOrder === 'asc' ? 'desc' : 'asc')}
            >
              {sortOrder === 'asc' ? 'Ascendente ↑' : 'Descendente ↓'}
            </button>
          </div>
        </div>
        <div className="catalog-summary" aria-live="polite">
          <span>{videos.length} videos</span>
          <span>{videos.filter((video) => video.autor === user.name).length} propios</span>
        </div>
        {visibleVideos.length > 0 ? (
          <div className="video-list" data-testid="video-list">
            {visibleVideos.map((video) => {
              const isOwner = video.autor === user.name;
              return (
                <article className="video-card" key={video.id}>
                  <div className="video-thumbnail" style={{ backgroundColor: video.color }}><span aria-hidden="true">▶</span></div>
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
                        <button className="danger-text-button delete-video-button" type="button" aria-label={`Eliminar ${video.titulo}`} onClick={() => setDeletingVideo(video)}>Eliminar</button>
                      </div>
                    )}
                  </div>
                </article>
              );
            })}
          </div>
        ) : (
          <p className="empty-catalog">No hay videos que mostrar en esta página.</p>
        )}
        <nav className="pagination" aria-label="Paginación">
          <label className="page-size-control">Videos por página
            <select aria-label="Videos por página" value={pageSize} onChange={(event) => changePageSize(Number(event.target.value))}>
              <option value={5}>5</option>
              <option value={10}>10</option>
              <option value={20}>20</option>
            </select>
          </label>
          <div className="page-navigation">
            <button className="page-button" type="button" aria-label="Página anterior" disabled={currentPage === 1} onClick={() => setPage(currentPage - 1)}>←</button>
            {Array.from({ length: totalPages }, (_, index) => index + 1).map((pageNumber) => (
              <button
                className={`page-button ${currentPage === pageNumber ? 'active' : ''}`}
                type="button"
                key={pageNumber}
                aria-label={`Página ${pageNumber}`}
                aria-current={currentPage === pageNumber ? 'page' : undefined}
                onClick={() => setPage(pageNumber)}
              >
                {pageNumber}
              </button>
            ))}
            <button className="page-button" type="button" aria-label="Página siguiente" disabled={currentPage === totalPages} onClick={() => setPage(currentPage + 1)}>→</button>
          </div>
          <span className="page-count">Página {currentPage} de {totalPages}</span>
        </nav>
      </section>
      {editingVideo && editingVideo.autor === user.name && (
        <MetadataEditor
          video={editingVideo}
          onClose={() => setEditingVideoId(null)}
          onSave={updateVideo}
        />
      )}
      {deletingVideo && deletingVideo.autor === user.name && (
        <div className="modal-overlay">
          <section className="metadata-modal confirm-modal" role="dialog" aria-modal="true" aria-labelledby="delete-dialog-title">
            <p className="eyebrow">Eliminar publicación</p>
            <h2 id="delete-dialog-title">¿Eliminar este video?</h2>
            <p>Se eliminará <strong>{deletingVideo.titulo}</strong> del catálogo mock. Esta acción no se puede deshacer.</p>
            <div className="modal-actions">
              <button className="secondary-button" type="button" onClick={() => setDeletingVideo(null)}>Cancelar</button>
              <button className="danger-button" type="button" onClick={deleteVideo}>Confirmar eliminación</button>
            </div>
          </section>
        </div>
      )}
    </main>
  );
}

function MetadataEditor({
  video,
  onClose,
  onSave,
}: {
  video: CatalogVideo;
  onClose: () => void;
  onSave: (video: CatalogVideo) => void;
}) {
  const [title, setTitle] = useState(video.titulo);
  const [theme, setTheme] = useState(video.tema);
  const [access, setAccess] = useState<CatalogVideo['estado_acceso']>(video.estado_acceso);
  const [tags, setTags] = useState(video.etiquetas.join(', '));
  const [error, setError] = useState('');

  function submit(event: FormEvent<HTMLFormElement>) {
    event.preventDefault();
    const normalizedTitle = title.trim();
    const normalizedTheme = theme.trim();
    if (!normalizedTitle || !normalizedTheme) {
      setError('El título y el tema no pueden estar vacíos.');
      return;
    }

    onSave({
      ...video,
      titulo: normalizedTitle,
      tema: normalizedTheme,
      estado_acceso: access,
      etiquetas: tags.split(',').map((tag) => tag.trim()).filter(Boolean),
    });
  }

  return (
    <div className="modal-overlay">
      <section className="metadata-modal" role="dialog" aria-modal="true" aria-labelledby="metadata-dialog-title">
        <p className="eyebrow">Gestión de metadata</p>
        <h2 id="metadata-dialog-title">Editar video</h2>
        <p className="modal-description">Actualiza los datos de <strong>{video.titulo}</strong>.</p>
        <form className="metadata-form" onSubmit={submit}>
          <label htmlFor="metadata-title">Título</label>
          <input id="metadata-title" value={title} onChange={(event) => setTitle(event.target.value)} required />
          <label htmlFor="metadata-theme">Tema</label>
          <input id="metadata-theme" value={theme} onChange={(event) => setTheme(event.target.value)} required />
          <label htmlFor="metadata-access">Visibilidad</label>
          <select id="metadata-access" value={access} onChange={(event) => setAccess(event.target.value as CatalogVideo['estado_acceso'])}>
            <option value="público">Público</option>
            <option value="privado">Privado</option>
          </select>
          <label htmlFor="metadata-tags">Etiquetas <span>(separadas por comas)</span></label>
          <input id="metadata-tags" value={tags} onChange={(event) => setTags(event.target.value)} />
          {error && <p className="form-error" role="alert">{error}</p>}
          <div className="modal-actions">
            <button className="secondary-button" type="button" onClick={onClose}>Cancelar</button>
            <button className="primary-button" type="submit">Guardar cambios</button>
          </div>
        </form>
      </section>
    </div>
  );
}

export default Catalog;
