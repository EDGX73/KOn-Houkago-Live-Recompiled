package com.edgx73.konrecompiled;

import android.content.BroadcastReceiver;
import android.content.Context;
import android.content.Intent;
import android.content.pm.PackageInstaller;
import android.widget.Toast;

/**
 * Receives PackageInstaller's result and reports it in the current app language.
 *
 * <p>For STATUS_PENDING_USER_ACTION Android includes the system confirmation
 * intent in EXTRA_INTENT; it must be started from here.
 */
public final class InstallResultReceiver extends BroadcastReceiver {
    public static final String ACTION = "com.edgx73.konrecompiled.INSTALL_RESULT";

    @Override
    public void onReceive(Context context, Intent intent) {
        if (intent == null || !ACTION.equals(intent.getAction())) {
            return;
        }
        final Context localized = LocalizedActivity.wrap(context);
        final int status = intent.getIntExtra(
                PackageInstaller.EXTRA_STATUS, PackageInstaller.STATUS_FAILURE);
        final String detail = intent.getStringExtra(PackageInstaller.EXTRA_STATUS_MESSAGE);

        switch (status) {
            case PackageInstaller.STATUS_PENDING_USER_ACTION: {
                final Intent confirmation = intent.getParcelableExtra(Intent.EXTRA_INTENT);
                if (confirmation != null) {
                    confirmation.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK);
                    try {
                        context.startActivity(confirmation);
                    } catch (RuntimeException error) {
                        toast(localized, localized.getString(R.string.install_result_open_failed));
                    }
                } else {
                    toast(localized, localized.getString(R.string.install_result_no_confirmation));
                }
                break;
            }
            case PackageInstaller.STATUS_SUCCESS:
                toast(localized, localized.getString(R.string.install_result_success));
                break;
            case PackageInstaller.STATUS_FAILURE_ABORTED:
                toast(localized, localized.getString(R.string.install_result_cancelled));
                break;
            case PackageInstaller.STATUS_FAILURE_BLOCKED:
                toast(localized, localized.getString(R.string.install_result_blocked));
                break;
            case PackageInstaller.STATUS_FAILURE_CONFLICT:
                toast(localized, localized.getString(R.string.install_result_conflict));
                break;
            case PackageInstaller.STATUS_FAILURE_INCOMPATIBLE:
                toast(localized, localized.getString(R.string.install_result_incompatible));
                break;
            case PackageInstaller.STATUS_FAILURE_INVALID:
                toast(localized, localized.getString(R.string.install_result_invalid));
                break;
            case PackageInstaller.STATUS_FAILURE_STORAGE:
                toast(localized, localized.getString(R.string.install_result_storage));
                break;
            case PackageInstaller.STATUS_FAILURE:
            default:
                toast(localized, localized.getString(R.string.install_result_failed)
                        + (detail == null || detail.isEmpty() ? "." : ": " + detail));
                break;
        }
    }

    private static void toast(Context context, String text) {
        Toast.makeText(context, text, Toast.LENGTH_LONG).show();
    }
}
