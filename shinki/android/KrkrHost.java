package org.shinkirou.krk2;

import android.app.Activity;
import java.lang.ref.WeakReference;
import java.util.concurrent.CompletableFuture;
import java.util.concurrent.ExecutionException;
import java.util.concurrent.TimeUnit;
import java.util.concurrent.TimeoutException;
import org.krkrsd.app.SDL;

/** The Manager owns the Activity. SDL only supplies engine services. */
public final class KrkrHost {
    private static WeakReference<Activity> preparedActivity = new WeakReference<>(null);
    private static CompletableFuture<Void> activation;
    private static native void bindSDL();

    public static synchronized void prepareActivity(Activity host) {
        preparedActivity = new WeakReference<>(host);
    }

    // Cancel UI work before NativeActivity waits for the thread opening a core.
    public static synchronized void cancelActivation(Activity host) {
        if (preparedActivity.get() != host) return;
        preparedActivity.clear();
        if (activation != null) activation.cancel(false);
        activation = null;
    }

    public static synchronized void releaseActivity(Activity host) {
        if (SDL.getContext() == host) SDL.setContext(null);
    }

    public static void initializeForActivation() throws InterruptedException, ExecutionException, TimeoutException {
        final Activity host;
        final CompletableFuture<Void> ready;
        synchronized (KrkrHost.class) {
            host = preparedActivity.get();
            if (host == null || host.isFinishing() || host.isDestroyed())
                throw new IllegalStateException("KRKR_ACTIVITY_UNAVAILABLE");
            if (SDL.getContext() == host) return;
            if (activation != null) throw new IllegalStateException("KRKR_ACTIVATION_PENDING");
            ready = new CompletableFuture<>();
            activation = ready;
        }
        try {
            host.runOnUiThread(() -> activateOnUiThread(host, ready));
            ready.get(5, TimeUnit.SECONDS);
        } finally {
            synchronized (KrkrHost.class) {
                if (activation == ready) activation = null;
            }
        }
    }

    private static synchronized void activateOnUiThread(Activity host, CompletableFuture<Void> ready) {
        if (activation != ready) return;
        try {
            if (preparedActivity.get() != host || host.isFinishing() || host.isDestroyed())
                throw new IllegalStateException("KRKR_ACTIVITY_UNAVAILABLE");
            initializeServices(host);
            ready.complete(null);
        } catch (RuntimeException | Error failure) {
            ready.completeExceptionally(failure);
        }
    }

    public static void initialize(Activity host)
            throws InterruptedException, ExecutionException, TimeoutException {
        prepareActivity(host);
        initializeForActivation();
    }

    private static void initializeServices(Activity host) {
        bindSDL();
        SDL.setupJNI();
        SDL.initialize();
        SDL.setContext(host);
    }
}
