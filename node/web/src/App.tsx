import { useState } from 'react';
import type { FormEvent, ReactNode } from 'react';
import Catalog from './Catalog';
import { demoCredentials, mockLogin, mockRegister } from './userMocks';
import type { MockUser } from './userMocks';

type View = 'login' | 'register' | 'catalog';

function App() {
  const [view, setView] = useState<View>('login');
  const [currentUser, setCurrentUser] = useState<MockUser | null>(null);

  const handleLogin = (email: string, password: string) => {
    const result = mockLogin(email, password);
    if (result.success) {
      setCurrentUser(result.user);
      setView('catalog');
    }
    return result;
  };

  const handleRegister = (name: string, email: string, password: string) => {
    const result = mockRegister(name, email, password);
    if (result.success) {
      setCurrentUser(result.user);
      setView('catalog');
    }
    return result;
  };

  if (view === 'catalog' && currentUser) {
    return (
      <Catalog
        user={currentUser}
        onLogout={() => {
          setCurrentUser(null);
          setView('login');
        }}
      />
    );
  }

  return view === 'login' ? (
    <Login onLogin={handleLogin} onRegister={() => setView('register')} />
  ) : (
    <Register onRegister={handleRegister} onLogin={() => setView('login')} />
  );
}

export default App;

type LoginProps = {
  onLogin: (email: string, password: string) => ReturnType<typeof mockLogin>;
  onRegister: () => void;
};

function Login({ onLogin, onRegister }: LoginProps) {
  const [email, setEmail] = useState('');
  const [password, setPassword] = useState('');
  const [error, setError] = useState('');

  function submit(event: FormEvent<HTMLFormElement>) {
    event.preventDefault();
    const result = onLogin(email, password);
    if (!result.success) setError(result.message);
  }

  return (
    <AuthLayout eyebrow="Tu streaming académico" title="Bienvenido a TEC-Flix" subtitle="Descubre, comparte y disfruta videos creados por la comunidad TEC.">
      <form className="auth-form" onSubmit={submit}>
        <label htmlFor="login-email">Correo electrónico</label>
        <input id="login-email" className="login-email" type="email" value={email} onChange={(event) => setEmail(event.target.value)} placeholder="nombre@ejemplo.com" required />
        <label htmlFor="login-password">Contraseña</label>
        <input id="login-password" className="login-password" type="password" value={password} onChange={(event) => setPassword(event.target.value)} placeholder="Ingresa tu contraseña" required />
        {error && <p className="form-error" role="alert">{error}</p>}
        <button className="primary-button login-submit" type="submit">Iniciar sesión</button>
      </form>
      <div className="demo-hint">
        <strong>Cuenta demo</strong>
        <span>{demoCredentials.email} · {demoCredentials.password}</span>
      </div>
      <p className="auth-switch">¿Aún no tienes una cuenta? <button className="text-button register-link" type="button" onClick={onRegister}>Regístrate</button></p>
    </AuthLayout>
  );
}

type RegisterProps = {
  onRegister: (name: string, email: string, password: string) => ReturnType<typeof mockRegister>;
  onLogin: () => void;
};

function Register({ onRegister, onLogin }: RegisterProps) {
  const [name, setName] = useState('');
  const [email, setEmail] = useState('');
  const [password, setPassword] = useState('');
  const [error, setError] = useState('');

  function submit(event: FormEvent<HTMLFormElement>) {
    event.preventDefault();
    if (password.length < 8) {
      setError('La contraseña debe tener al menos 8 caracteres.');
      return;
    }
    const result = onRegister(name, email, password);
    if (!result.success) setError(result.message);
  }

  return (
    <AuthLayout eyebrow="Únete a la comunidad" title="Crea tu cuenta" subtitle="Regístrate para guardar tus videos y compartirlos con otros usuarios.">
      <form className="auth-form" onSubmit={submit}>
        <label htmlFor="register-name">Nombre</label>
        <input id="register-name" type="text" value={name} onChange={(event) => setName(event.target.value)} placeholder="Tu nombre" required />
        <label htmlFor="register-email">Correo electrónico</label>
        <input id="register-email" type="email" value={email} onChange={(event) => setEmail(event.target.value)} placeholder="nombre@ejemplo.com" required />
        <label htmlFor="register-password">Contraseña</label>
        <input id="register-password" type="password" value={password} onChange={(event) => setPassword(event.target.value)} placeholder="Mínimo 8 caracteres" minLength={8} required />
        {error && <p className="form-error" role="alert">{error}</p>}
        <button className="primary-button" type="submit">Crear cuenta</button>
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
