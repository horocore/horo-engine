package org.horocore.questpreview;

import android.app.NativeActivity;
import org.json.*;
import java.nio.charset.StandardCharsets;
import android.graphics.*;
import android.net.LocalServerSocket;
import android.net.LocalSocket;
import android.os.Bundle;
import android.view.*;
import java.io.*;
import java.util.ArrayDeque;

// Android owns transport. Only the OpenXR render thread accesses GPU state.
public final class EditorActivity extends NativeActivity {
    private java.nio.ByteBuffer atlas, latest, spare;
    private volatile boolean linked;
    private volatile LocalSocket client;
    private LocalServerSocket server;
    private volatile boolean closed;
    private volatile boolean visible;
    private final ArrayDeque<int[]> pending = new ArrayDeque<>();
    @Override public void onCreate(Bundle state) {
        super.onCreate(state);

        try {
            server = new LocalServerSocket("horo.editor.link.v2");
            new Thread(this::listen,"Horo USB").start();
        } catch (IOException e) {
            android.util.Log.e("HoroLink","USB unavailable");
        }
    }

    @Override public void onStart() { super.onStart(); visible=true; }
    @Override public void onStop() {
        visible=false;
        if(client!=null) closeClient();
        super.onStop();
    }
    private void closeClient() {
        LocalSocket socket=client;
        if(socket!=null) try { socket.close(); } catch(IOException ignored) {}
    }
    @Override public void onDestroy() {
        closed=true;
        closeClient();
        if(server!=null) try { server.close(); } catch(IOException ignored) {}
        super.onDestroy();
    }
    private void listen() {
        while(!closed) {
            try(LocalSocket socket=server.accept()) {
                // Only Android's USB debugging daemon may deliver frames.
                if(socket.getPeerCredentials().getUid()!=2000 || !visible) continue;
                client=socket;
                socket.setSoTimeout(10000);
                DataInputStream in=new DataInputStream(socket.getInputStream());
                DataOutputStream out=new DataOutputStream(new BufferedOutputStream(socket.getOutputStream()));
                out.writeInt(0x484c4e32);
                out.flush();
                java.nio.channels.ReadableByteChannel channel = java.nio.channels.Channels.newChannel(in);
                while (visible && !closed) {
                    int fontSize = in.readInt();
                    int frameSize = in.readInt();
                    if (fontSize < 0 || fontSize > 67108872 || frameSize < 0 || frameSize > 8388608) break;
                    java.nio.ByteBuffer font = fontSize == 0 ? null : readPacket(channel, null, fontSize);
                    if (frameSize > 0) {
                        java.nio.ByteBuffer frame;
                        synchronized (this) {
                            frame = spare;
                            spare = null;
                        }
                        frame = readPacket(channel, frame, frameSize);
                        synchronized (this) {
                            if (font != null) atlas = font;
                            if (latest != null) spare = latest;
                            latest = frame;
                            linked = true;
                        }
                    }
                    synchronized(pending) {
                        out.writeInt(pending.size());
                        while(!pending.isEmpty()) for(int value:pending.remove()) out.writeInt(value);
                    }
                    out.flush();
                }
            } catch(IOException ignored) {
                if(closed) return;

            } finally {
                client=null;
                synchronized (this) { linked=false; latest=null; atlas=null; spare=null; }
                synchronized(pending){pending.clear();}
            }
        }
    }

    private static java.nio.ByteBuffer readPacket(java.nio.channels.ReadableByteChannel channel,
            java.nio.ByteBuffer buffer, int size) throws IOException {
        if (buffer == null || buffer.capacity() < size)
            buffer = java.nio.ByteBuffer.allocateDirect(Math.max(size, 1024 * 1024));
        buffer.clear().limit(size);
        while (buffer.hasRemaining()) if (channel.read(buffer) < 0) throw new EOFException();
        buffer.flip();
        return buffer;
    }

    public synchronized java.nio.ByteBuffer takeFrame() {
        if (atlas != null) return null;
        java.nio.ByteBuffer result = latest;
        latest = null;
        return result;
    }

    public synchronized java.nio.ByteBuffer takeAtlas() {
        java.nio.ByteBuffer result = atlas;
        atlas = null;
        return result;
    }

    public synchronized void recycle(java.nio.ByteBuffer frame) {
        if (spare == null) spare = frame;
    }

    public boolean linked() { return linked; }

    private static final String[] KEYS = {
        "1234567890-=", "qwertyuiopğü", "asdfghjklşi,", "zxcvbnmöç.:/",
        "⇧     _?!↵⌫×"
    };
    public int keyCode(int index, boolean upper) {
        if (index == 58) return 8;
        if (index == 57) return 13;
        char key = KEYS[index/12].charAt(index%12);
        return upper ? Character.toUpperCase(key) : key;
    }

    public Bitmap keyboard(boolean upper) {
        Bitmap image=Bitmap.createBitmap(1440,600,Bitmap.Config.ARGB_8888);
        Canvas canvas=new Canvas(image);
        canvas.drawColor(0xff101720);
        Paint paint=new Paint(Paint.ANTI_ALIAS_FLAG);
        paint.setTextSize(52);
        paint.setTextAlign(Paint.Align.CENTER);
        for (int i=0;i<60;i++) {
            int x=i%12*120, y=i/12*120;
            paint.setColor(0xff223142);
            canvas.drawRoundRect(x+5,y+5,x+115,y+115,12,12,paint);
            paint.setColor(Color.WHITE);
            String label=i==58?"⌫":i==57?"↵":i==51?"␣":Character.toString((char)keyCode(i,upper));
            canvas.drawText(label,x+60,y+79,paint);
        }
        return image;
    }
    // The native picker supplies the same normalized dimensions used for drawing.
    public Bitmap help() {
        Bitmap image = Bitmap.createBitmap(1400, 980, Bitmap.Config.ARGB_8888);
        Canvas canvas = new Canvas(image);
        canvas.drawColor(0xff172332);
        Paint paint = new Paint(Paint.ANTI_ALIAS_FLAG);
        paint.setColor(0xff85e3ff);
        paint.setTextSize(61);
        canvas.drawText("Kontroller    /    Sol çubuğa basarak kapat", 58, 95, paint);
        paint.setColor(0xfff0f5fb);
        paint.setTextSize(46);
        String[] lines = {
            "A   Palet ve onay      X   Seç / Taşı      Y   Mesh ekle",
            "Taşı modunda sağ tetikle tut. B ile iptal et.",
            "Sağ çubuk   Yana ve ileri geri taşı. Basınca yaklaştır.",
            "Sağ kavrama   Hassas ayar",
            "Sol kavrama + sol çubuk   Büyüt / küçült",
            "Sol tetik + sol çubuk   Döndür / eğ",
            "İkisi birlikte   Yatay dönüş ve dikey ölçek",
            "Tutarken X   Kutu hizalamayı aç / kapat",
            "Yeşil halka   Hizalandı. Sağ tetiği bırak."
        };
        int y = 206;
        for (String line : lines) {
            canvas.drawText(line, 58, y, paint);
            y += 88;
        }
        return image;
    }

    public Bitmap palette(float orbit, float radius) {
        Bitmap image = Bitmap.createBitmap(1024, 1024, Bitmap.Config.ARGB_8888);
        Canvas c = new Canvas(image);
        c.translate(512, 512);
        Paint p = new Paint(Paint.ANTI_ALIAS_FLAG);
        p.setStrokeCap(Paint.Cap.ROUND);
        p.setStrokeJoin(Paint.Join.ROUND);
        p.setTextAlign(Paint.Align.CENTER);
        p.setTypeface(Typeface.create("sans-serif-medium", Typeface.NORMAL));
        p.setColor(0xff485768);
        c.drawCircle(0, 0, 507, p);
        p.setColor(0xff101722);
        c.drawCircle(0, 0, 503, p);
        p.setColor(0xff243142);
        c.drawCircle(0, 0, 180, p);
        p.setColor(0xff151e2a);
        c.drawCircle(0, 0, 175, p);
        p.setColor(0xff86e5f7);
        p.setTextSize(72);
        c.drawText("+", 0, -47, p);
        p.setColor(0xfff1f5fb);
        p.setTextSize(44);
        c.drawText("Add Mesh", 0, 12, p);
        p.setColor(0xffb7c8df);
        p.setTextSize(28);
        c.drawText("A Seç  ·  B İptal", 0, 79, p);

        String[] names = {"Seç", "Taşı", "Geri al", "Hiyerarşi", "Özellikler", "Alt panel", "Editör", "Klavye"};
        int[] colors = {0xff69ceff, 0xff70e4bd, 0xffffbd72, 0xffc7a6ff,
                        0xffff9fba, 0xff9aaeff, 0xfff5dc77, 0xff80dce5};
        for (int i = 0; i < names.length; i++) {
            double angle = i * Math.PI / 4;
            c.save();
            c.translate((float)Math.sin(angle)*1024*orbit, -(float)Math.cos(angle)*1024*orbit);
            p.setStyle(Paint.Style.FILL);
            p.setColor(colors[i]);
            c.drawCircle(0, 0, 1024*radius, p);
            p.setColor(0xff101923);
            p.setTextSize(36);
            c.drawText(names[i], 0, 61, p);
            c.translate(0, -29);
            p.setStrokeWidth(7);
            p.setStyle(Paint.Style.STROKE);
            toolIcon(c, p, i);
            c.restore();
        }
        return image;
    }

    private static void toolIcon(Canvas c, Paint p, int i) {
        switch (i) {
            case 0:
                Path arrow = new Path();
                arrow.moveTo(-26,-34);
                arrow.lineTo(32,-6);
                arrow.lineTo(8,1);
                arrow.lineTo(24,26);
                arrow.lineTo(10,34);
                arrow.lineTo(-5,9);
                arrow.lineTo(-20,27);
                arrow.close();
                p.setStyle(Paint.Style.FILL);
                c.drawPath(arrow,p);
                break;
            case 1:
                for(int j=0;j<4;j++) {
                    c.drawLine(0,0,0,-34,p);
                    c.drawLine(-11,-22,0,-34,p);
                    c.drawLine(11,-22,0,-34,p);
                    c.rotate(90);
                }
                break;
            case 2:
                c.drawArc(-30,-28,30,32,175,-305,false,p);
                c.drawLine(-31,0,-38,-20,p);
                c.drawLine(-31,0,-13,-10,p);
                break;
            case 3:
                c.drawCircle(0,-24,10,p);
                c.drawLine(0,-14,0,0,p);
                c.drawLine(-25,0,25,0,p);
                for(int x:new int[]{-25,25}) {
                    c.drawLine(x,0,x,14,p);
                    c.drawCircle(x,24,10,p);
                }
                break;
            case 4:
                for(int y=-22;y<=22;y+=22) {
                    int x=y==0?14:-14;
                    c.drawLine(-32,y,x-9,y,p);
                    c.drawCircle(x,y,8,p);
                    c.drawLine(x+9,y,32,y,p);
                }
                break;
            default:
                c.drawRoundRect(-38,-27,38,27,6,6,p);
                if(i==5) c.drawLine(-38,6,38,6,p);
                if(i==6) {
                    c.drawLine(-38,-10,38,-10,p);
                    c.drawLine(-12,-10,-12,27,p);
                }
                if(i==7) {
                    for(int x=-24;x<=24;x+=12)
                        for(int y=-14;y<=0;y+=12) c.drawPoint(x,y,p);
                    c.drawLine(-16,13,16,13,p);
                }
        }
    }

    public void pointer(int type, float x, float y){
        if(client==null) return;
        synchronized(pending) {
            if(type==0 && !pending.isEmpty() && pending.getLast()[0]==0) pending.removeLast();
            if(pending.size()>=64) {pending.clear();pending.add(new int[]{2,0,0});}
            pending.add(new int[]{type,Math.round(65535*x),Math.round(65535*y)});
        }
    }

    /** Reads only the saved, bounded primitive preview, without executing project scripts. */
    public float[] sceneData() throws Exception {
        byte[] bytes;
        try(InputStream input=getAssets().open("main.horo")){
            bytes=new byte[input.available()];
            if(bytes.length>4194304)throw new IOException();
            new DataInputStream(input).readFully(bytes);
        }
        JSONObject scene=new JSONObject(new String(bytes,StandardCharsets.UTF_8));
        JSONArray objects=scene.getJSONArray("objects");
        if(scene.getInt("schemaVersion")!=1 || objects.length()>512) throw new IOException();
        float[] data=new float[objects.length()*14];
        int i=0;
        for(int index=0;index<objects.length();index++){
            JSONObject o=objects.getJSONObject(index);
            JSONObject mesh=o.optJSONObject("primitiveMesh"),ed=o.getJSONObject("editor");
            if(mesh==null||!ed.optBoolean("visible",true))continue;
            if(!o.isNull("parent") || mesh.getInt("version")!=1)throw new IOException();
            JSONObject t=o.getJSONObject("transform"),params=mesh.getJSONObject("parameters");
            String id=mesh.getString("id");
            boolean cyl=id.equals("primitive.mesh.cylinder");
            if(!cyl&&!id.equals("primitive.mesh.box"))throw new IOException();
            data[i++]=cyl?1:0;
            for(int j=0;j<3;j++)data[i++]=(float)t.getJSONArray("translation").getDouble(j);
            for(int j=0;j<4;j++)data[i++]=(float)t.getJSONArray("rotation").getDouble(j);
            for(int j=0;j<3;j++){
                double extent=cyl?(j==1?params.getDouble("height"):2*params.getDouble("radius")):params.getJSONArray("size").getDouble(j);
                data[i++]=(float)(extent*t.getJSONArray("scale").getDouble(j));
            }
            JSONArray rgb=ed.optJSONArray("tint");
            for(int j=0;j<3;j++)data[i++]=(rgb==null?180:rgb.getInt(j))/255f;
        }
        for(float n:data)if(!Float.isFinite(n))throw new IOException();
        return java.util.Arrays.copyOf(data,i);
    }
}
