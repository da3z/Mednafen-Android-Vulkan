package org.mednafen.vulkan;

import android.app.*;
import android.content.*;
import android.content.pm.ActivityInfo;
import android.graphics.Color;
import android.net.Uri;
import android.os.*;
import android.provider.Settings;
import android.text.*;
import android.view.*;
import android.widget.*;
import java.io.*;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.util.*;
import java.util.concurrent.*;
import org.json.*;

/** Native Android adaptation of Mednaffe's game list and Glade settings groups. GPL-3.0-or-later. */
public final class FrontendActivity extends Activity {
    @Override protected void attachBaseContext(Context base) {
        super.attachBaseContext(EnglishLocale.wrap(base));
    }
    private LinearLayout root, body, left, right;
    private TextView status;
    private JSONObject schema;
    private MednafenConfig config;
    private String tab="Game List", group="video", query="", selected="";
    private boolean ready, scanning;
    private final List<File> games=new ArrayList<>();
    private final ExecutorService worker=Executors.newSingleThreadExecutor();
    private final Handler handler=new Handler(Looper.getMainLooper());
    private int INK=0xffeeeeee;
    private static final int BLUE=0xff669fe0;
    private boolean dark=true;

    @Override public void onCreate(Bundle state) {
        dark=getPreferences(0).getBoolean("dark",true);
        setTheme(dark?android.R.style.Theme_Material_NoActionBar_Fullscreen:android.R.style.Theme_Material_Light_NoActionBar_Fullscreen);
        INK=dark?0xffeeeeee:0xff222a34;
        super.onCreate(state); setRequestedOrientation(ActivityInfo.SCREEN_ORIENTATION_LANDSCAPE);
        getWindow().addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
        if(state!=null){tab=state.getString("tab","Game List");group=state.getString("group","video");}
        selected=getPreferences(0).getString("selected","");
        showPermission();
    }
    @Override protected void onResume() {
        super.onResume();
        if(UserStorage.allowed()) {
            try {
                UserStorage.prepare();
                if(schema==null) try(InputStream in=getAssets().open("mednaffe-ui.json")) {
                    ByteArrayOutputStream out=new ByteArrayOutputStream(); byte[] b=new byte[8192]; int n;
                    while((n=in.read(b))!=-1) out.write(b,0,n);
                    schema=new JSONObject(new String(out.toByteArray(),StandardCharsets.UTF_8));
                    JSONObject apple=new JSONObject();apple.put("id","apple2");apple.put("name","Apple II");apple.put("kind","system");apple.put("fields",new JSONArray());schema.getJSONArray("groups").put(apple);
                }
                File sharedConfig=new File(UserStorage.root(),"mednafen.cfg");
                File runtimeConfig=new File(UserStorage.runtime(this),"mednafen.cfg");
                if(!emulatorRunning() && runtimeConfig.isFile() && runtimeConfig.lastModified()>sharedConfig.lastModified())
                    Files.copy(runtimeConfig.toPath(),sharedConfig.toPath(),java.nio.file.StandardCopyOption.REPLACE_EXISTING);
                config=new MednafenConfig(new File(UserStorage.root(),"mednafen.cfg"),schema.getJSONObject("defaults"));
                if(!emulatorRunning()) {
                    config.set("filesys.path_firmware",UserStorage.firmware().getAbsolutePath()); N64Profile.apply(config); config.save();
                }
                ready=true; render(); if(tab.equals("Game List")) scan();
            } catch(Exception e) { ready=false; showPermission(); error(e); }
        } else { ready=false; showPermission(); }
    }
    private boolean emulatorRunning() {
        ActivityManager am=(ActivityManager)getSystemService(ACTIVITY_SERVICE);
        List<ActivityManager.RunningAppProcessInfo> ps=am.getRunningAppProcesses();
        if(ps!=null) for(ActivityManager.RunningAppProcessInfo p:ps) if(p.processName.equals(getPackageName())) return true;
        return false;
    }
    private int dp(int v) { return (int)(v*getResources().getDisplayMetrics().density+.5f); }
    private LinearLayout column() { LinearLayout l=new LinearLayout(this); l.setOrientation(1); return l; }
    private LinearLayout row() { LinearLayout l=new LinearLayout(this); l.setOrientation(0); l.setGravity(Gravity.CENTER_VERTICAL); return l; }
    private TextView text(String s,int size) { TextView v=new TextView(this); v.setText(s);v.setTextColor(INK);v.setTextSize(size);v.setPadding(dp(10),dp(6),dp(10),dp(6));return v; }
    private Button button(String label,Runnable action) { Button b=new Button(this);b.setText(label);b.setAllCaps(false);b.setTextSize(14);b.setOnClickListener(v->action.run());return b; }
    private void error(Exception e) { new AlertDialog.Builder(this).setTitle("Mednafen").setMessage(e.toString()).setPositiveButton("OK",null).show(); }
    private void showPermission() {
        root=column();root.setPadding(dp(28),dp(18),dp(28),dp(18));root.setBackgroundColor(dark?Color.BLACK:0xfff2f3f5);setContentView(root);
        root.addView(text("Mednafen Vulkan · Mednaffe",26));
        root.addView(text("Shared folder: "+UserStorage.root()+"\nBIOS: "+UserStorage.firmware()+"\n\nAllow file access so the app can create these folders. Put your own BIOS files in firmware. BIOS files are not included in the APK.",18));
        root.addView(button("Allow file access",()-> {
            try { startActivity(new Intent(Settings.ACTION_MANAGE_APP_ALL_FILES_ACCESS_PERMISSION,Uri.parse("package:"+getPackageName()))); }
            catch(Exception e) { try { startActivity(new Intent(Settings.ACTION_MANAGE_ALL_FILES_ACCESS_PERMISSION)); } catch(Exception x) { error(x); } }
        }));
        root.addView(button("Check access",()->onResume()));
    }
    private void render() {
        if(!ready) return;
        root=column();root.setBackgroundColor(dark?Color.BLACK:0xfff1f2f4);root.setPadding(dp(8),dp(2),dp(8),dp(4));setContentView(root);
        LinearLayout title=row();title.addView(text("Mednafen Vulkan",22),new LinearLayout.LayoutParams(0,-2,1));
        title.addView(button("Files",()->fileMenu())); title.addView(button("Help",()->about()));root.addView(title);
        LinearLayout tabs=row(); for(String s:new String[]{"Game List","Global Settings","Systems","Logs"}) {
            Button b=button(s,()->{tab=s;query="";render();});if(s.equals(tab)) b.setTextColor(BLUE);
            tabs.addView(b,new LinearLayout.LayoutParams(0,-2,1));
        } root.addView(tabs);
        body=row();body.setGravity(Gravity.TOP);root.addView(body,new LinearLayout.LayoutParams(-1,0,1));
        status=text(UserStorage.root().toString(),12);root.addView(status);
        if(tab.equals("Game List")) renderGames(); else if(tab.equals("Logs")) renderLogs(); else renderSettings();
    }
    private void renderGames() {
        LinearLayout pane=column();body.addView(pane,new LinearLayout.LayoutParams(-1,-1));
        LinearLayout tools=row();tools.addView(button("Game folders…",()->manageFolders()));
        tools.addView(button("Refresh",()->scan()));
        tools.addView(text("Supply your own ROMs and BIOS files",13),new LinearLayout.LayoutParams(0,-2,1));
        tools.addView(button("Launch",()->launch()));pane.addView(tools);
        EditText find=new EditText(this);find.setSingleLine();find.setTextSize(15);find.setHint("Search games");find.setText(query);pane.addView(find);
        LinearLayout list=column();ScrollView scroll=new ScrollView(this);scroll.addView(list);pane.addView(scroll,new LinearLayout.LayoutParams(-1,0,1));
        Runnable fill=()-> {
            list.removeAllViews();
            for(File f:games) if(f.getName().toLowerCase(Locale.ROOT).contains(query.toLowerCase(Locale.ROOT))) {
                Button b=button((f.getPath().equals(selected)?"▶  ":"")+f.getName()+"     ·     "+extension(f),()->{selected=f.getPath();getPreferences(0).edit().putString("selected",selected).apply();render();});
                b.setGravity(Gravity.LEFT|Gravity.CENTER_VERTICAL);list.addView(b,new LinearLayout.LayoutParams(-1,-2));
            }
            if(list.getChildCount()==0) list.addView(text(scanning?"Scanning for games…":"No games found. Copy game images to roms or add a game folder. Keep CD CUE/BIN files together.",17));
        };fill.run();
        find.addTextChangedListener(new TextWatcher(){public void beforeTextChanged(CharSequence s,int st,int c,int a){}public void onTextChanged(CharSequence s,int st,int before,int count){query=s.toString();fill.run();}public void afterTextChanged(Editable e){}});
        status.setText("Games: "+games.size()+"  ·  Folders: "+libraryFolders().size()+"  ·  "+new File(UserStorage.root(),"roms"));
    }
    private static String extension(File f) { String n=f.getName();int i=n.lastIndexOf('.');return i<0?"":n.substring(i+1).toLowerCase(Locale.ROOT); }
    private void collect(File folder,List<File> found,Set<String> seen,int depth) throws IOException {
        if(depth>24||!seen.add(folder.getCanonicalPath())) return;
        File[] fs=folder.listFiles();if(fs==null) return;
        for(File f:fs) { if(f.isDirectory()) collect(f,found,seen,depth+1);
            else if(Arrays.asList("nes","fds","unf","unif","sfc","smc","gb","gbc","gba","sms","gg","md","gen","smd","pce","sgx","cue","ccd","toc","m3u","vb","vboy","lnx","ngp","ngc","ws","wsc","zip","a26","dsk","woz","z64","v64","n64").contains(extension(f))) found.add(f);
        }
    }
    private void scan() {
        if(scanning) return;scanning=true;
        List<File> folders=libraryFolders();
        worker.execute(()-> { List<File> found=new ArrayList<>();Exception failure=null;
            try { Set<String> seen=new HashSet<>();for(File dir:folders)collect(dir,found,seen,0);found.sort((a,b)->a.getName().compareToIgnoreCase(b.getName())); } catch(Exception e){failure=e;}
            final Exception err=failure;handler.post(()->{scanning=false;games.clear();games.addAll(found);if(!isFinishing()&&tab.equals("Game List")) render();if(err!=null)error(err);});
        });
    }
    private List<File> libraryFolders() {
        LinkedHashSet<String> paths=new LinkedHashSet<>();paths.add(new File(UserStorage.root(),"roms").toString());
        try {JSONArray extras=new JSONArray(getPreferences(0).getString("folders","[]"));for(int i=0;i<extras.length();i++)paths.add(extras.getString(i));}catch(JSONException ignored){}
        List<File> result=new ArrayList<>();for(String path:paths)result.add(new File(path));return result;
    }
    private void manageFolders() {
        List<File> folders=libraryFolders();String[] names=new String[folders.size()];
        for(int i=0;i<names.length;i++) names[i]=(i==0?"Default: ":"")+folders.get(i).toString();
        new AlertDialog.Builder(this).setTitle("Game folders")
            .setItems(names,(d,i)->{
                if(i==0){new AlertDialog.Builder(this).setMessage("Default game folder:\n"+folders.get(0)).setPositiveButton("OK",null).show();return;}
                new AlertDialog.Builder(this).setMessage("Remove this folder from the list?\n"+folders.get(i)+"\nFiles will remain on the device.")
                    .setPositiveButton("Remove",(x,w)->{folders.remove(i);saveFolders(folders);scan();}).setNegativeButton("Cancel",null).show();
            }).setPositiveButton("Add folder…",(d,w)->chooseDirectory(Environment.getExternalStorageDirectory())).setNegativeButton("Close",null).show();
    }
    private void saveFolders(List<File> folders) {
        JSONArray extra=new JSONArray();String base=new File(UserStorage.root(),"roms").toString();
        for(File f:folders)if(!f.toString().equals(base))extra.put(f.toString());
        getPreferences(0).edit().putString("folders",extra.toString()).apply();
    }
    private void chooseDirectory(File dir) {
        File[] fs=dir.listFiles(File::isDirectory);List<File> dirs=fs==null?new ArrayList<>():new ArrayList<>(Arrays.asList(fs));dirs.sort((a,b)->a.getName().compareToIgnoreCase(b.getName()));
        List<String> names=new ArrayList<>();if(dir.getParentFile()!=null)names.add("↑ ..");for(File d:dirs)names.add(d.getName());
        new AlertDialog.Builder(this).setTitle(dir.toString()).setItems(names.toArray(new String[0]),(d,i)->{if(dir.getParentFile()!=null&&i==0)chooseDirectory(dir.getParentFile());else chooseDirectory(dirs.get(i-(dir.getParentFile()!=null?1:0)));})
            .setPositiveButton("Add folder",(d,w)->{List<File> folders=libraryFolders();if(!folders.contains(dir))folders.add(dir);saveFolders(folders);scan();})
            .setNeutralButton("Shared storage",(d,w)->chooseDirectory(Environment.getExternalStorageDirectory())).setNegativeButton("Cancel",null).show();
    }
    private void renderSettings() {
        left=column();ScrollView nav=new ScrollView(this);nav.addView(left);body.addView(nav,new LinearLayout.LayoutParams(dp(210),-1));
        LinearLayout content=column();body.addView(content,new LinearLayout.LayoutParams(0,-1,1));
        List<JSONObject> groups=new ArrayList<>();JSONArray gs=schema.optJSONArray("groups");String kind=tab.equals("Systems")?"system":"global";
        for(int i=0;i<gs.length();i++){JSONObject g=gs.optJSONObject(i);if(kind.equals(g.optString("kind")))groups.add(g);}
        boolean exists=group.equals("all")||group.equals("appearance");for(JSONObject g:groups)if(group.equals(g.optString("id")))exists=true;
        if(!exists)group=groups.isEmpty()?"all":groups.get(0).optString("id");
        if(kind.equals("global")) left.addView(button("Appearance",()->{group="appearance";query="";render();}));
        for(JSONObject g:groups)left.addView(button(g.optString("name"),()->{group=g.optString("id");query="";render();}));
        left.addView(button("All settings",()->{group="all";query="";renderAll();}));
        EditText find=new EditText(this);find.setTextSize(14);find.setSingleLine();find.setHint("Search settings");find.setText(query);content.addView(find);
        ScrollView scroll=new ScrollView(this);right=column();scroll.addView(right);content.addView(scroll,new LinearLayout.LayoutParams(-1,0,1));
        Runnable fill=()->fillSettings(groups);fill.run();
        find.addTextChangedListener(new TextWatcher(){public void beforeTextChanged(CharSequence s,int st,int c,int a){}public void onTextChanged(CharSequence s,int st,int before,int count){query=s.toString();fill.run();}public void afterTextChanged(Editable e){}});
    }
    private void renderAll() { render();group="all";fillSettings(Collections.emptyList()); }
    private void fillSettings(List<JSONObject> groups) {
        right.removeAllViews();
        if(group.equals("appearance")) {
            right.addView(text("Interface theme",20));
            for(boolean black:new boolean[]{true,false}) right.addView(button((dark==black?"✓  ":"")+(black?"Black":"Light"),()->{
                getPreferences(0).edit().putBoolean("dark",black).apply();recreate();
            }));
            right.addView(text("Your selection is saved across app restarts.",14));return;
        }
        if(group.equals("n64"))right.addView(text("Fixed accuracy profile: Cached Interpreter · ParaLLEl-RSP · ParaLLEl-RDP 1× · full VI filters and dithering · 5% deadzone · Expansion Pak · no overclock · four Memory Paks.\nOnly Window and shader settings are editable.",14));
        List<JSONObject> fields=new ArrayList<>();
        if(group.equals("all")) {
            List<String> keys=new ArrayList<>(config.values.keySet());Collections.sort(keys);
            for(String k:keys) { JSONObject f=new JSONObject();try {f.put("key",k);f.put("label",k);f.put("help",schema.getJSONObject("descriptions").optString(k));}catch(Exception ignored){}fields.add(f); }
        } else for(JSONObject g:groups)if(group.equals(g.optString("id"))) {JSONArray fs=g.optJSONArray("fields");for(int i=0;i<fs.length();i++)fields.add(fs.optJSONObject(i));}
        int count=0;String q=query.toLowerCase(Locale.ROOT);
        if(tab.equals("Systems")) for(JSONObject g:groups) if(group.equals(g.optString("id"))) {
            String key=group+".vulkan.shader";
            String value=config.get(key);
            right.addView(button("Vulkan / RetroArch Slang\n"+(value.isEmpty()?"Disabled":value),()->chooseShader(key,UserStorage.shaders())));
            right.addView(text("Select before starting a game. Folder: "+UserStorage.shaders()+"\nA .slangp preset requires its dependencies and textures.",13));
        }
        for(JSONObject f:fields) {
            String key=f.optString("key"),label=f.optString("label",key);
            if(!N64Profile.editable(key))continue;
            if(!(key+" "+label).toLowerCase(Locale.ROOT).contains(q))continue;
            if(count++>=100)continue;
            Button b=button(label+"\n"+key+"  =  "+config.get(key),()->edit(f));b.setGravity(Gravity.LEFT|Gravity.CENTER_VERTICAL);b.setTextSize(13);right.addView(b,new LinearLayout.LayoutParams(-1,-2));
        }
        if(count>100)right.addView(text("Showing the first 100 of "+count+". Refine your search.",14));
        status.setText("BIOS: "+UserStorage.firmware()+"  ·  Settings are saved immediately");
    }
    private void edit(JSONObject f) {
        if(!N64Profile.editable(f.optString("key")))return;
        if(emulatorRunning()) { new AlertDialog.Builder(this).setMessage("End the game first: the emulator is using the configuration.").setPositiveButton("OK",null).show();return; }
        if(f.optString("key").endsWith(".vulkan.shader")){chooseShader(f.optString("key"),UserStorage.shaders());return;}
        String key=f.optString("key");if(key.equals("filesys.path_firmware")) {new AlertDialog.Builder(this).setMessage("The BIOS folder is detected on this device:\n"+UserStorage.firmware()).setPositiveButton("OK",null).show();return;}
        String type=f.optString("type"),values=f.optString("values");
        if(type.equals("MedCheckButton")) {saveSetting(key,config.get(key).equals("1")?"0":"1");return;}
        if(type.equals("MedComboBox")&&!values.isEmpty()) {String[] items=values.split("\n");new AlertDialog.Builder(this).setTitle(key).setItems(items,(d,w)->saveSetting(key,items[w])).setNegativeButton("Cancel",null).show();return;}
        LinearLayout box=column();TextView hint=text(f.optString("help")+(type.equals("MedRange")?"\nRange: "+values:""),13);box.addView(hint);
        EditText entry=new EditText(this);entry.setSingleLine();entry.setText(config.get(key));box.addView(entry);
        AlertDialog dialog=new AlertDialog.Builder(this).setTitle(key).setView(box).setPositiveButton("Save",null).setNeutralButton("Default",(d,w)->saveSetting(key,schema.optJSONObject("defaults").optString(key,config.get(key)))).setNegativeButton("Cancel",null).create();
        dialog.setOnShowListener(v->dialog.getButton(-1).setOnClickListener(b->{
            try {String value=entry.getText().toString();if(type.equals("MedRange")){String[] limits=values.split(",");double n=Double.parseDouble(value);if(!Double.isFinite(n)||n<Double.parseDouble(limits[0])||n>Double.parseDouble(limits[1])||(limits.length>3&&limits[3].equals("0")&&n!=Math.rint(n)))throw new IllegalArgumentException("Out of range");}
                saveSetting(key,value);dialog.dismiss();
            }catch(Exception e){entry.setError(e.getMessage());}
        }));dialog.show();
    }
    private void saveSetting(String key,String value) {if(!N64Profile.editable(key))return;try{config.set(key,value);config.save();render();}catch(Exception e){error(e);} }
    private void chooseShader(String key,File directory) {
        if(emulatorRunning()) {new AlertDialog.Builder(this).setMessage("End the game first. Shaders cannot be enabled, disabled or changed during gameplay.").setPositiveButton("OK",null).show();return;}
        try {
            File base=UserStorage.shaders().getCanonicalFile(), dir=directory.getCanonicalFile();
            if(!dir.equals(base)&&!dir.toPath().startsWith(base.toPath()))throw new IOException("Select a preset inside "+base);
            File[] entries=dir.listFiles(f->f.isDirectory()||f.getName().toLowerCase(Locale.ROOT).endsWith(".slangp"));
            if(entries==null)throw new IOException("Cannot read "+dir);
            Arrays.sort(entries,(a,b)->a.isDirectory()!=b.isDirectory()?(a.isDirectory()?-1:1):a.getName().compareToIgnoreCase(b.getName()));
            List<String> labels=new ArrayList<>();List<File> files=new ArrayList<>();
            if(!dir.equals(base)){labels.add("↑  ..");files.add(dir.getParentFile());}
            for(File f:entries){labels.add((f.isDirectory()?"📁  ":"")+f.getName());files.add(f);}
            new AlertDialog.Builder(this).setTitle(key+"\n"+base.toPath().relativize(dir.toPath())).setItems(labels.toArray(new String[0]),(d,w)->{
                File file=files.get(w);if(file.isDirectory())chooseShader(key,file);else {
                    try {File chosen=file.getCanonicalFile();if(!chosen.toPath().startsWith(base.toPath()))throw new IOException("The preset must be inside "+base);saveSetting(key,chosen.getAbsolutePath());}catch(IOException e){error(e);}
                }
            }).setNeutralButton("Disable",(d,w)->saveSetting(key,"")).setNegativeButton("Cancel",null).show();
        }catch(Exception e){error(e);}
    }
    private void launch() {
        if(selected.isEmpty()||!new File(selected).isFile()){new AlertDialog.Builder(this).setMessage("Select a game from the list.").setPositiveButton("OK",null).show();return;}
        if(emulatorRunning()) { Intent resume=new Intent(this,MednafenActivity.class);startActivity(resume,displayOptions());return;}
        final String[] systems={"auto","nes","snes","snes_faust","gb","gba","sms","gg","md","pce","pce_fast","psx","ss","pcfx","vb","lynx","ngp","wswan","apple2","n64"};
        LinearLayout box=column();Spinner module=new Spinner(this);module.setAdapter(new ArrayAdapter<String>(this,android.R.layout.simple_spinner_dropdown_item,systems));box.addView(text(new File(selected).getName(),16));box.addView(text("Core (auto — detect from game image)",14));box.addView(module);
        CheckBox net=new CheckBox(this);net.setText("Netplay · "+config.get("netplay.host")+":"+config.get("netplay.port"));box.addView(net);
        new AlertDialog.Builder(this).setTitle("Launch").setView(box).setPositiveButton("Launch",(d,w)->{
            try {config.set("filesys.path_firmware",UserStorage.firmware().getAbsolutePath());N64Profile.apply(config);config.save();JSONArray args=new JSONArray();String m=systems[module.getSelectedItemPosition()];if(!m.equals("auto")){args.put("-force_module");args.put(m);}if(net.isChecked())args.put("-connect");args.put(selected);
                File runtime=UserStorage.runtime(this);
                if(!runtime.isDirectory()&&!runtime.mkdirs())throw new IOException("Cannot create "+runtime);
                Files.copy(config.file.toPath(),new File(runtime,"mednafen.cfg").toPath(),java.nio.file.StandardCopyOption.REPLACE_EXISTING);
                Intent intent=new Intent(this,MednafenActivity.class).putExtra("home",runtime.toString()).putExtra("frontend",true).putExtra("args",args.toString());startActivity(intent,displayOptions());
            }catch(Exception e){error(e);}
        }).setNegativeButton("Cancel",null).show();
    }
    private Bundle displayOptions() {ActivityOptions o=ActivityOptions.makeBasic();o.setLaunchDisplayId(0);return o.toBundle();}
    private void renderLogs() {
        ScrollView scroll=new ScrollView(this);TextView log=text("",13);log.setTextIsSelectable(true);StringBuilder s=new StringBuilder();
        for(String name:new String[]{"stdout.txt","stderr.txt"}){s.append("\n=== ").append(name).append(" ===\n");try{byte[] b=Files.readAllBytes(new File(UserStorage.runtime(this),name).toPath());s.append(new String(b,Math.max(0,b.length-64000),Math.min(b.length,64000),StandardCharsets.UTF_8));}catch(IOException e){s.append("The log is empty.\n");}}
        log.setText(s);scroll.addView(log);body.addView(scroll,new LinearLayout.LayoutParams(-1,-1));
    }
    private void fileMenu() {
        new AlertDialog.Builder(this).setTitle("Files").setItems(new String[]{"BIOS folder","Game folders…","Refresh list","View configuration settings"},(d,w)->{
            if(w==0)new AlertDialog.Builder(this).setTitle("BIOS / firmware").setMessage(UserStorage.firmware()+"\n\nCopy your own BIOS files to this folder using a file manager or USB. See the Mednafen documentation for required filenames. BIOS files are not included in the APK.").setPositiveButton("OK",null).show();
            if(w==1)manageFolders();if(w==2)scan();if(w==3){tab="Global Settings";query="";renderAll();}
        }).show();
    }
    private void about() {
        AboutDialog.show(this, INK);
    }
    @Override protected void onSaveInstanceState(Bundle out){out.putString("tab",tab);out.putString("group",group);super.onSaveInstanceState(out);}
    @Override protected void onDestroy(){worker.shutdown();super.onDestroy();}
}
