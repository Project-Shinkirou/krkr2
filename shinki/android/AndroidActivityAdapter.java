package org.shinkirou.krk2;

import android.app.Activity;

public final class AndroidActivityAdapter implements org.shinkirou.shinkiemu.AndroidActivityAdapter {
    @Override public void attached(Activity activity) { KrkrHost.prepareActivity(activity); }
    @Override public void resumed() { /* Focus arrives via the CoreKit event queue. */ }
    @Override public void paused() { /* Focus arrives via the CoreKit event queue. */ }
    @Override public void detaching(Activity activity) { KrkrHost.cancelActivation(activity); }
    @Override public void detached(Activity activity) { KrkrHost.releaseActivity(activity); }
}
