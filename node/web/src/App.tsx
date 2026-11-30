import { useState } from 'react';
import type { FormEvent, ReactNode } from 'react';
import Catalog from './Catalog';
import { login, register, type AuthenticatedUser } from './api';

type View = 'login' | 'register' | 'catalog';

const SESSION_STORAGE_KEY = 'tecflix-session';

function App() {
  const [currentUser, setCurrentUser] = useState<AuthenticatedUser | null>(() => readStoredUser());
  const [view, setView] = useState<View>(() => currentUser ? 'catalog' : 'login');

  const handleLogin = async (username: string, password: string) => {
    const user = await login(username.trim(), password);
    startSession(user);
  };

  const handleRegister = async (username: string, password: string) => {
    const user = await register(username.trim(), password);
    startSession(user);
  };

  const handleLogout = () => {
    window.sessionStorage.removeItem(SESSION_STORAGE_KEY);
    setCurrentUser(null);
    setView('login');
  };

  function startSession(user: AuthenticatedUser) {
    window.sessionStorage.setItem(SESSION_STORAGE_KEY, JSON.stringify(user));
    setCurrentUser(user);
    setView('catalog');
  }

  if (view === 'catalog' && currentUser) {
    return <Catalog user={currentUser} onLogout={handleLogout} />;
  }

  return view === 'login' ? (
    <Login onLogin={handleLogin} onRegister={() => setView('register')} />
  ) : (
    <Register onRegister={handleRegister} onLogin={() => setView('login')} />
  );
}

export default App;

function readStoredUser(): AuthenticatedUser | null {
  const storedSession = window.sessionStorage.getItem(SESSION_STORAGE_KEY);
  if (!storedSession) return null;

  let parsed: unknown;
  try {
    parsed = JSON.parse(storedSession);
  } catch {
    window.sessionStorage.removeItem(SESSION_STORAGE_KEY);
    return null;
  }

  if (
    typeof parsed === 'object'
    && parsed !== null
    && 'username' in parsed
    && typeof parsed.username === 'string'
    && 'token' in parsed
    && typeof parsed.token === 'string'
  ) {
    return { username: parsed.username, token: parsed.token };
  }

  window.sessionStorage.removeItem(SESSION_STORAGE_KEY);
  return null;
}

type LoginProps = {
  onLogin: (username: string, password: string) => Promise<void>;
  onRegister: () => void;
};

function Login({ onLogin, onRegister }: LoginProps) {
  const [username, setUsername] = useState('');
  const [password, setPassword] = useState('');
  const [error, setError] = useState('');
  const [submitting, setSubmitting] = useState(false);

  async function submit(event: FormEvent<HTMLFormElement>) {
    event.preventDefault();
    setError('');
    setSubmitting(true);
    try {
      await onLogin(username, password);
    } catch (requestError) {
      setError(requestError instanceof Error ? requestError.message : 'No se pudo iniciar sesión.');
    } finally {
      setSubmitting(false);
    }
  }

  return (
    <AuthLayout eyebrow="Tu streaming académico" title="Bienvenido a TEC-Flix" subtitle="Descubre, comparte y disfruta videos creados por la comunidad TEC.">
      <form className="auth-form" onSubmit={(event) => void submit(event)}>
        <label htmlFor="login-email">Nombre de usuario</label>
        <input id="login-email" className="login-email" type="text" autoComplete="username" value={username} onChange={(event) => setUsername(event.target.value)} placeholder="Tu nombre de usuario" maxLength={49} required />
        <label htmlFor="login-password">Contraseña</label>
        <input id="login-password" className="login-password" type="password" value={password} onChange={(event) => setPassword(event.target.value)} placeholder="Ingresa tu contraseña" required />
        {error && <p className="form-error" role="alert">{error}</p>}
        <button className="primary-button login-submit" type="submit" disabled={submitting}>{submitting ? 'Iniciando sesión…' : 'Iniciar sesión'}</button>
      </form>
      <p className="auth-switch">¿Aún no tienes una cuenta? <button className="text-button register-link" type="button" onClick={onRegister}>Regístrate</button></p>
    </AuthLayout>
  );
}

type RegisterProps = {
  onRegister: (username: string, password: string) => Promise<void>;
  onLogin: () => void;
};

function Register({ onRegister, onLogin }: RegisterProps) {
  const [username, setUsername] = useState('');
  const [password, setPassword] = useState('');
  const [error, setError] = useState('');
  const [submitting, setSubmitting] = useState(false);

  async function submit(event: FormEvent<HTMLFormElement>) {
    event.preventDefault();
    setError('');
    setSubmitting(true);
    try {
      await onRegister(username, password);
    } catch (requestError) {
      setError(requestError instanceof Error ? requestError.message : 'No se pudo crear la cuenta.');
    } finally {
      setSubmitting(false);
    }
  }

  return (
    <AuthLayout eyebrow="Únete a la comunidad" title="Crea tu cuenta" subtitle="Regístrate para guardar tus videos y compartirlos con otros usuarios.">
      <form className="auth-form" onSubmit={(event) => void submit(event)}>
        <label htmlFor="register-username">Nombre de usuario</label>
        <input id="register-username" type="text" autoComplete="username" value={username} onChange={(event) => setUsername(event.target.value)} placeholder="Tu nombre de usuario" maxLength={49} required />
        <label htmlFor="register-password">Contraseña</label>
        <input id="register-password" type="password" autoComplete="new-password" value={password} onChange={(event) => setPassword(event.target.value)} placeholder="Ingresa tu contraseña" required />
        {error && <p className="form-error" role="alert">{error}</p>}
        <button className="primary-button" type="submit" disabled={submitting}>{submitting ? 'Creando cuenta…' : 'Crear cuenta'}</button>
      </form>
      <p className="auth-switch">¿Ya tienes una cuenta? <button className="text-button" type="button" onClick={onLogin}>Inicia sesión</button></p>
    </AuthLayout>
  );
}

function AuthLayout({ eyebrow, title, subtitle, children }: { eyebrow: string; title: string; subtitle: string; children: ReactNode }) {
  return (
    <main className="auth-page">
      <section className="brand-panel">
        <div className="brand-mark">TF</div>
        <p className="brand-name">TEC<span>-Flix</span></p>
        <p className="brand-tagline">Tu conocimiento, en movimiento.</p>
      </section>
      <section className="auth-panel">
        <div className="auth-card">
          <p className="eyebrow">{eyebrow}</p>
          <h1>{title}</h1>
          <p className="subtitle">{subtitle}</p>
          {children}
        </div>
      </section>
    </main>
  );
}
