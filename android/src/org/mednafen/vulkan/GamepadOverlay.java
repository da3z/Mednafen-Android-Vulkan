package org.mednafen.vulkan;

import android.content.SharedPreferences;
import android.graphics.*;
import android.os.Handler;
import android.view.MotionEvent;
import android.view.View;
import android.util.SparseArray;
import org.json.*;
import java.io.*;
import java.util.*;

/** Multi-touch game controls; no SDL surface resize, focus change, or key binding edits. */
final class GamepadOverlay extends View {
    private final MednafenActivity activity;
    private final SharedPreferences preferences;
    private final Handler handler = new Handler();
    private final Paint paint = new Paint(Paint.ANTI_ALIAS_FLAG | Paint.FILTER_BITMAP_FLAG);
    private final ArrayList<Control> controls = new ArrayList<>();
    private final SparseArray<Finger> fingers = new SparseArray<>();
    private final HashMap<String,Bitmap> images = new HashMap<>();
    private final TreeSet<String> pressed = new TreeSet<>();
    private String core = "", source = "";
    private float aspect = 16f/9f;
    private boolean enabled, supported, sticks = true, stopped;
    private int opacity = 70;
    private final int[] axes = new int[4];
    private final RectF switchRect = new RectF();

    private static final class Control {
        String[] actions;
        String image, label;
        float x,y,rx,ry;
        boolean radial, stick, glow;
        int analog = -1;
    }
    private static final class Finger {
        Control control;
        float x,y;
    }

    GamepadOverlay(MednafenActivity activity) {
        super(activity);
        this.activity = activity;
        preferences = activity.getSharedPreferences("GamepadOverlay", 0);
        setFocusable(false);
        setVisibility(GONE);
        handler.post(pollCore);
    }

    private final Runnable pollCore = new Runnable() {
        public void run() {
            if (stopped) return;
            String info = MednafenActivity.nativeGamepadInfo();
            String actual = info.split(";", -1)[0];
            if (!actual.isEmpty() && !actual.equals(core)) load(actual);
            handler.postDelayed(this, 250);
        }
    };

    private void load(String actual) {
        release();
        core = actual;
        controls.clear();
        source = "";
        supported = false;
        try (InputStream stream = activity.getAssets().open("gamepads/"+core+".json")) {
            ByteArrayOutputStream bytes = new ByteArrayOutputStream();
            byte[] buffer = new byte[4096]; int count;
            while ((count=stream.read(buffer))!=-1) bytes.write(buffer,0,count);
            JSONObject profile = new JSONObject(bytes.toString("UTF-8"));
            source = profile.getString("source");
            aspect = (float)profile.getDouble("aspect");
            JSONArray descriptors = profile.getJSONArray("descriptors");
            for (int i=0;i<descriptors.length();i++) {
                JSONObject d=descriptors.getJSONObject(i);
                Control c=new Control();
                JSONArray names=d.getJSONArray("actions");
                c.actions=new String[names.length()];
                for (int j=0;j<names.length();j++) c.actions[j]=names.getString(j);
                c.x=(float)d.getDouble("x"); c.y=(float)d.getDouble("y");
                c.rx=(float)d.getDouble("rx"); c.ry=(float)d.getDouble("ry");
                c.radial=d.getString("shape").equals("radial");
                c.image=d.getString("image"); c.label=d.optString("label", "");
                c.stick=d.getBoolean("stick"); c.glow=d.getBoolean("glow");
                if (c.actions[0].equals("analog_left")) c.analog=0;
                if (c.actions[0].equals("analog_right")) c.analog=2;
                if (!c.image.isEmpty() && !images.containsKey(c.image))
                    try (InputStream png=activity.getAssets().open("gamepads/"+c.image)) {
                        images.put(c.image, BitmapFactory.decodeStream(png));
                    }
                controls.add(c);
            }
            supported=true;
        } catch (IOException e) {
            if (!core.equals("apple2")) android.util.Log.e("Mednafen", "Missing gamepad: "+core,e);
        } catch (JSONException e) { throw new IllegalStateException("Invalid gamepad profile "+core,e); }
        enabled=preferences.getBoolean(core+".enabled",false) && supported;
        opacity=preferences.getInt(core+".opacity",70);
        sticks=preferences.getBoolean(core+".sticks",true);
        setVisibility(enabled ? VISIBLE : GONE);
        invalidate();
    }

    String coreName() { return core.isEmpty() ? "loading" : core; }
    boolean supported() { return supported; }
    boolean enabled() { return enabled; }
    int opacity() { return opacity; }
    void setOverlayEnabled(boolean value) {
        release(); enabled=value && supported;
        preferences.edit().putBoolean(core+".enabled",enabled).apply();
        setVisibility(enabled ? VISIBLE : GONE); invalidate();
    }
    void setOpacity(int value) {
        opacity=Math.max(0,Math.min(100,value));
        preferences.edit().putInt(core+".opacity",opacity).apply(); invalidate();
    }
    void toggleSticks() {
        release(); sticks=!sticks;
        preferences.edit().putBoolean(core+".sticks",sticks).apply(); invalidate();
    }
    void stop() { stopped=true; handler.removeCallbacks(pollCore); release(); }
    void release() {
        fingers.clear(); pressed.clear(); Arrays.fill(axes,0);
        MednafenActivity.nativeTouch("",0,0,0,0); invalidate();
    }

    private boolean shown(Control c) { return sticks || !c.stick; }
    private float radiusX(Control c) { return c.rx*getWidth(); }
    private RectF bounds(Control c) {
        float x=c.x*getWidth(), y=c.y*getHeight(), rx=radiusX(c), ry=c.ry*getWidth()/aspect;
        return new RectF(x-rx,y-ry,x+rx,y+ry);
    }
    private void updateSwitchRect() {
        float width=getWidth()*.13f, height=getHeight()*.062f;
        switchRect.set(getWidth()*.5f-width/2,getHeight()*.055f,getWidth()*.5f+width/2,getHeight()*.055f+height);
    }
    @Override protected void onDraw(Canvas canvas) {
        super.onDraw(canvas);
        if (!enabled) return;
        for (Control c:controls) {
            if (!shown(c)) continue;
            RectF box=bounds(c);
            if (c.analog>=0) {
                float dx=axes[c.analog]/32767f*box.width()*.3f;
                float dy=axes[c.analog+1]/32767f*box.height()*.3f;
                box.offset(dx,dy);
            }
            boolean down=false;
            for (String action:c.actions) if (pressed.contains(action)) down=true;
            paint.setAlpha(Math.min(255,Math.round(opacity*2.55f*(down?1.4f:1f))));
            Bitmap bitmap=images.get(c.image);
            if (bitmap!=null) canvas.drawBitmap(bitmap,null,box,paint);
            if (!c.label.isEmpty()) drawPill(canvas,box,c.label);
        }
        if (core.equals("psx")) {
            updateSwitchRect();
            drawPill(canvas,switchRect,sticks?"Hide sticks":"Show sticks");
        }
    }
    private void drawPill(Canvas canvas, RectF box, String text) {
        paint.setColor(Color.WHITE); paint.setAlpha(Math.round(opacity*2.55f));
        paint.setStyle(Paint.Style.STROKE); paint.setStrokeWidth(Math.max(1,getHeight()/540f));
        canvas.drawRoundRect(box,box.height()/2,box.height()/2,paint);
        paint.setStyle(Paint.Style.FILL); paint.setTextAlign(Paint.Align.CENTER);
        paint.setTextSize(box.height()*.42f);
        canvas.drawText(text,box.centerX(),box.centerY()-(paint.ascent()+paint.descent())/2,paint);
    }
    private Control hit(float x,float y) {
        Control best=null; float score=Float.MAX_VALUE;
        for (Control c:controls) {
            if (!shown(c) || c.actions[0].equals("nul")) continue;
            float rx=radiusX(c), ry=c.ry*getWidth()/aspect;
            if (rx<=0 || ry<=0) continue;
            float dx=(x-c.x*getWidth())/rx, dy=(y-c.y*getHeight())/ry;
            float distance=dx*dx+dy*dy;
            boolean inside=c.radial ? distance<=1 : Math.abs(dx)<=1 && Math.abs(dy)<=1;
            if (inside && distance<score) { best=c; score=distance; }
        }
        return best;
    }
    @Override public boolean onTouchEvent(MotionEvent event) {
        if (!enabled) return false;
        int action=event.getActionMasked(), index=event.getActionIndex(), id=event.getPointerId(index);
        if (action==MotionEvent.ACTION_CANCEL) { release(); return true; }
        if (action==MotionEvent.ACTION_DOWN || action==MotionEvent.ACTION_POINTER_DOWN) {
            updateSwitchRect();
            if (core.equals("psx") && switchRect.contains(event.getX(index),event.getY(index))) {
                toggleSticks(); return true;
            }
            Finger f=new Finger();
            f.control=hit(event.getX(index),event.getY(index));
            fingers.put(id,f);
        }
        if (action==MotionEvent.ACTION_UP || action==MotionEvent.ACTION_POINTER_UP) fingers.remove(id);
        pressed.clear(); Arrays.fill(axes,0);
        for (int i=0;i<event.getPointerCount();i++) {
            Finger f=fingers.get(event.getPointerId(i)); if (f==null) continue;
            f.x=event.getX(i); f.y=event.getY(i);
            if (f.control==null || f.control.analog<0) f.control=hit(f.x,f.y);
            Control c=f.control; if (c==null) continue;
            if (c.analog>=0) {
                float dx=(f.x-c.x*getWidth())/(radiusX(c)*.75f);
                float dy=(f.y-c.y*getHeight())/(c.ry*getWidth()/aspect*.75f);
                float length=(float)Math.sqrt(dx*dx+dy*dy);
                if (length>.12f) {
                    float scale=Math.max(1,length);
                    axes[c.analog]=Math.round(dx/scale*32767); axes[c.analog+1]=Math.round(dy/scale*32767);
                }
            } else for (String name:c.actions) if (!name.equals("nul")) pressed.add(name);
        }
        MednafenActivity.nativeTouch(android.text.TextUtils.join(" ",pressed),axes[0],axes[1],axes[2],axes[3]);
        invalidate(); return true;
    }
    String status() {
        JSONObject json=new JSONObject();
        try {
            json.put("core",core).put("source",source).put("supported",supported).put("enabled",enabled)
                .put("opacity",opacity).put("sticks",sticks).put("native",MednafenActivity.nativeGamepadInfo())
                .put("width",getWidth()).put("height",getHeight()).put("pressed",new JSONArray(pressed));
            JSONArray regions=new JSONArray();
            for (Control c:controls) if (shown(c) && !c.actions[0].equals("nul")) {
                JSONObject region=new JSONObject();
                region.put("actions",new JSONArray(Arrays.asList(c.actions))).put("x",c.x*getWidth()).put("y",c.y*getHeight());
                regions.put(region);
            }
            json.put("controls",regions);
        } catch (JSONException e) { throw new IllegalStateException(e); }
        return json.toString();
    }
}
