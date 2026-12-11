import React, { createContext, useContext, useEffect } from 'react';
import { useQuery, useQueryClient } from '@tanstack/react-query';
import { api, ApiError, setUnauthorizedHandler } from '@/api/client';
import type { MeResponse, User, UserLimits } from '@/api/types';

interface AuthState {
  me: MeResponse | null;
  user: User | null;
  limits: UserLimits | null;
  isLoading: boolean;
  isAuthenticated: boolean;
  logout: () => Promise<void>;
  refetchMe: () => void;
}

const AuthContext = createContext<AuthState | null>(null);

export const AuthProvider: React.FC<{ children: React.ReactNode }> = ({ children }) => {
  const queryClient = useQueryClient();

  const query = useQuery({
    queryKey: ['me'],
    queryFn: () => api.getMe(),
    retry: (failureCount, err) => {
      if (err instanceof ApiError && (err.status === 401 || err.status === 403)) {
        return false;
      }
      return failureCount < 1;
    },
    staleTime: 60_000,
  });

  useEffect(() => {
    setUnauthorizedHandler(() => {
      queryClient.setQueryData(['me'], null);
      queryClient.invalidateQueries({ queryKey: ['me'] });
    });
    return () => setUnauthorizedHandler(null);
  }, [queryClient]);

  const logout = async () => {
    try {
      await api.logout();
    } catch {
      // Clear local auth state even if the session was already expired or unreachable.
    } finally {
      await queryClient.cancelQueries();
      queryClient.setQueryData(['me'], null);
      queryClient.removeQueries({
        predicate: (q) => q.queryKey[0] !== 'me',
      });
      queryClient.getMutationCache().clear();
    }
  };

  const me = query.data ?? null;

  return (
    <AuthContext.Provider
      value={{
        me,
        user: me?.user ?? null,
        limits: me?.limits ?? null,
        isLoading: query.isLoading,
        isAuthenticated: Boolean(me?.user),
        logout,
        refetchMe: () => {
          void query.refetch();
        },
      }}
    >
      {children}
    </AuthContext.Provider>
  );
};

export function useAuth(): AuthState {
  const ctx = useContext(AuthContext);
  if (!ctx) {
    throw new Error('useAuth must be used within AuthProvider');
  }
  return ctx;
}
