import React from 'react';
import { BrowserRouter, Navigate, Route, Routes, useLocation } from 'react-router-dom';
import { QueryClient, QueryClientProvider } from '@tanstack/react-query';
import { AuthProvider, useAuth } from './auth/AuthContext';
import { MascotProvider } from './mascot/MascotContext';
import { AppShell } from './components/AppShell';
import { AzukiCharacter } from './mascot/AzukiCharacter';
import { LoginPage } from './pages/LoginPage';
import { FeedsPage } from './pages/FeedsPage';
import { WebhooksPage } from './pages/WebhooksPage';
import { DeliveriesPage } from './pages/DeliveriesPage';

const DslStudioPage = React.lazy(() =>
  import('./pages/DslStudioPage').then((m) => ({ default: m.DslStudioPage })),
);
const AdminPage = React.lazy(() =>
  import('./pages/AdminPage').then((m) => ({ default: m.AdminPage })),
);

const queryClient = new QueryClient({
  defaultOptions: {
    queries: {
      refetchOnWindowFocus: false,
      retry: 1,
    },
  },
});

const FullPageLoading: React.FC = () => (
  <div className="min-h-screen flex flex-col items-center justify-center gap-3">
    <AzukiCharacter mood="curious" className="w-36 h-36" />
    <div className="font-display text-base text-cocoa">小豆泥正在核对队员身份…</div>
  </div>
);

const ProtectedRoute: React.FC<{ children: React.ReactNode }> = ({ children }) => {
  const { isAuthenticated, isLoading } = useAuth();
  const location = useLocation();
  if (isLoading) return <FullPageLoading />;
  if (!isAuthenticated) {
    const redir = encodeURIComponent(location.pathname + location.search);
    return <Navigate to={`/login?redirect=${redir}`} replace />;
  }
  return <>{children}</>;
};

const AdminRoute: React.FC<{ children: React.ReactNode }> = ({ children }) => {
  const { user, isLoading } = useAuth();
  if (isLoading) return <FullPageLoading />;
  if (user?.role !== 'admin') {
    return <Navigate to="/feeds" replace />;
  }
  return <>{children}</>;
};

export const App: React.FC = () => (
  <QueryClientProvider client={queryClient}>
    <MascotProvider>
      <AuthProvider>
        <BrowserRouter>
          <Routes>
            <Route path="/login" element={<LoginPage />} />
            <Route
              path="/"
              element={
                <ProtectedRoute>
                  <AppShell />
                </ProtectedRoute>
              }
            >
              <Route index element={<Navigate to="/feeds" replace />} />
              <Route path="feeds" element={<FeedsPage />} />
              <Route
                path="dsl"
                element={
                  <React.Suspense fallback={<FullPageLoading />}>
                    <DslStudioPage />
                  </React.Suspense>
                }
              />
              <Route path="deliveries" element={<DeliveriesPage />} />
              <Route
                path="webhooks"
                element={
                  <AdminRoute>
                    <WebhooksPage />
                  </AdminRoute>
                }
              />
              <Route
                path="admin"
                element={
                  <AdminRoute>
                    <React.Suspense fallback={<FullPageLoading />}>
                      <AdminPage />
                    </React.Suspense>
                  </AdminRoute>
                }
              />
            </Route>
            <Route path="*" element={<Navigate to="/feeds" replace />} />
          </Routes>
        </BrowserRouter>
      </AuthProvider>
    </MascotProvider>
  </QueryClientProvider>
);

export default App;
