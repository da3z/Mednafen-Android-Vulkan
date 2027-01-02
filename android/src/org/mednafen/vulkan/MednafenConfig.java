package org.mednafen.vulkan;

import java.io.*;
import java.nio.charset.StandardCharsets;
import java.nio.file.*;
import java.util.*;
import org.json.*;

/** Preserves comments and unknown settings; only replaces values explicitly changed. */
final class MednafenConfig {
    final File file;
    final LinkedHashMap<String,String> values = new LinkedHashMap<>();
    private final LinkedHashMap<String,String> changes = new LinkedHashMap<>();
    private List<String> lines = new ArrayList<>();
    MednafenConfig(File file, JSONObject defaults) throws Exception {
        this.file=file;
        Iterator<String> keys=defaults.keys();
        while(keys.hasNext()) { String k=keys.next(); values.put(k,defaults.getString(k)); }
        if(file.exists()) {
            lines=Files.readAllLines(file.toPath(),StandardCharsets.UTF_8);
            for(String l:lines) if(!l.startsWith(";") && l.indexOf(' ')>0) {
                int s=l.indexOf(' '); values.put(l.substring(0,s),l.substring(s+1));
            }
        } else changes.putAll(values);
    }
    String get(String key) { String v=values.get(key); return v==null?"":v; }
    void set(String key,String value) {
        if(value.indexOf('\n')>=0||value.indexOf('\r')>=0||value.indexOf('\0')>=0) throw new IllegalArgumentException("Single-line values only");
        values.put(key,value); changes.put(key,value);
    }
    void save() throws IOException {
        if(changes.isEmpty()) return;
        List<String> out=new ArrayList<>(); Set<String> written=new HashSet<>();
        if(lines.isEmpty()) out.add(";VERSION 1.32.1");
        for(String l:lines) {
            int s=l.indexOf(' '); String key=s>0&&!l.startsWith(";")?l.substring(0,s):"";
            if(changes.containsKey(key)) { if(written.add(key)) out.add(key+" "+changes.get(key)); }
            else out.add(l);
        }
        for(Map.Entry<String,String> e:changes.entrySet()) if(written.add(e.getKey())) out.add(e.getKey()+" "+e.getValue());
        File tmp=new File(file.getPath()+".tmp");
        Files.write(tmp.toPath(),out,StandardCharsets.UTF_8);
        if(file.exists()) Files.copy(file.toPath(),new File(file.getPath()+".bak").toPath(),StandardCopyOption.REPLACE_EXISTING);
        try { Files.move(tmp.toPath(),file.toPath(),StandardCopyOption.REPLACE_EXISTING,StandardCopyOption.ATOMIC_MOVE); }
        catch(AtomicMoveNotSupportedException e) { Files.move(tmp.toPath(),file.toPath(),StandardCopyOption.REPLACE_EXISTING); }
        lines=out; changes.clear();
    }
}
