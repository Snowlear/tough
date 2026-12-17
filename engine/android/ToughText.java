package org.tough;

import android.app.Activity;
import android.app.AlertDialog;
import android.os.Handler;
import android.os.Looper;
import android.text.Editable;
import android.text.InputFilter;
import android.text.InputType;
import android.text.TextWatcher;
import android.view.WindowManager;
import android.view.inputmethod.EditorInfo;
import android.widget.EditText;
import android.widget.FrameLayout;

/**
 * Text input's Java half, for the engine's textin_android.c: a small dialog with a text field over the game, so the
 * system's own keyboard types into it (its suggestions, its accents, every language's letters). Only a game whose
 * code calls text_input_begin has this class. The C half calls show and hide from the game's thread; the dialog
 * lives on the main thread, and tells the C half its text as it changes and how it ended.
 */
final class ToughText {
    static native void changed(String text);
    static native void finished(int state);                               // 1 done, 2 cancelled

    private static final Handler main = new Handler(Looper.getMainLooper());
    private static AlertDialog dialog;
    private static boolean ended;

    static void show(final Activity activity, final String title, final String text, final int max, final String suggestions) {
        main.post(() -> {
            if (dialog != null) { dialog.dismiss(); dialog = null; }
            ended = false;
            final EditText field = new EditText(activity);
            field.setText(text);
            field.setSelection(text.length());
            field.setSingleLine(true);
            field.setFilters(new InputFilter[] { new InputFilter.LengthFilter(Math.max(1, max)) });
            field.setInputType(InputType.TYPE_CLASS_TEXT | InputType.TYPE_TEXT_FLAG_CAP_WORDS);
            field.setImeOptions(EditorInfo.IME_ACTION_DONE);
            field.addTextChangedListener(new TextWatcher() {
                public void beforeTextChanged(CharSequence s, int a, int b, int c) {}
                public void onTextChanged(CharSequence s, int a, int b, int c) {}
                public void afterTextChanged(Editable s) { changed(s.toString()); }
            });
            FrameLayout box = new FrameLayout(activity);
            int pad = (int) (20 * activity.getResources().getDisplayMetrics().density);
            box.setPadding(pad, pad / 2, pad, 0);
            box.addView(field);
            AlertDialog.Builder b = new AlertDialog.Builder(activity, android.R.style.Theme_DeviceDefault_Dialog_Alert);
            if (title.length() > 0) b.setTitle(title);
            b.setView(box);
            final String[] choices = suggestions.isEmpty() ? null : suggestions.split("\n");
            if (choices != null) b.setNeutralButton("🎲", null);
            b.setPositiveButton(android.R.string.ok, (d, w) -> end(1));
            b.setNegativeButton(android.R.string.cancel, (d, w) -> end(2));
            b.setOnCancelListener(d -> end(2));
            final AlertDialog dl = b.create();
            field.setOnEditorActionListener((v, id, ev) -> {
                if (id == EditorInfo.IME_ACTION_DONE) { end(1); dl.dismiss(); return true; }
                return false;
            });
            dl.getWindow().setSoftInputMode(WindowManager.LayoutParams.SOFT_INPUT_STATE_ALWAYS_VISIBLE
                    | WindowManager.LayoutParams.SOFT_INPUT_ADJUST_RESIZE);
            dialog = dl;
            dl.show();
            if (choices != null) {
                // A custom listener keeps the dialog and keyboard open until OK or Cancel.
                dl.getButton(AlertDialog.BUTTON_NEUTRAL).setOnClickListener(v -> {
                    int i = new java.util.Random().nextInt(choices.length);
                    if (choices[i].contentEquals(field.getText())) i = (i + 1) % choices.length;
                    field.setText(choices[i]);
                    field.setSelection(field.length());
                    field.requestFocus();
                });
            }
            field.requestFocus();
        });
    }

    static void hide() {
        main.post(() -> { if (dialog != null) { ended = true; dialog.dismiss(); dialog = null; } });
    }

    private static void end(int state) {
        if (ended) return;
        ended = true;
        finished(state);
    }
}
