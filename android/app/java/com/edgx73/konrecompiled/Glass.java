package com.edgx73.konrecompiled;

import android.content.Context;
import android.content.res.ColorStateList;
import android.graphics.*;
import android.graphics.drawable.*;
import android.view.Gravity;
import android.view.View;
import android.widget.Button;
import android.widget.LinearLayout;
import android.widget.ScrollView;

/** Native launcher surfaces. All gradients and paths are local, with no background render loop. */
final class Glass {
    static final int INK=0xff291c45, MUTED=0xff625777, BERRY=0xffac185a;
    static final int PLAY=0, SLIDERS=1, PAD=2, DISC=3, SAVE=4, UPDATE=5, HELP=6, DOWN=7, UP=8,NEWS=9,BUG=10;
    private static int dp(View v, int n) { return Math.round(v.getResources().getDisplayMetrics().density*n); }
    static void backdrop(View v) {
        v.setBackground(new Aurora());
    }

    static LinearLayout settingsPage(ScrollView scroll) {
        final int pad = dp(scroll, 20);
        scroll.setFillViewport(true);
        scroll.setClipToPadding(false);
        final LinearLayout root = new LinearLayout(scroll.getContext());
        root.setOrientation(LinearLayout.VERTICAL);
        backdrop(scroll);
        scroll.addView(root);
        scroll.setOnApplyWindowInsetsListener((view, insets) -> {
            final int left = insets.getSystemWindowInsetLeft();
            final int right = insets.getSystemWindowInsetRight();
            final int width = view.getResources().getDisplayMetrics().widthPixels - left - right;
            final int side = Math.max(pad, (width - dp(view, 680)) / 2);
            view.setPadding(left + side, pad + insets.getSystemWindowInsetTop(),
                    right + side, pad + insets.getSystemWindowInsetBottom());
            return insets;
        });
        return root;
    }

    private static final class Aurora extends Drawable {
        private final Paint p=new Paint(Paint.ANTI_ALIAS_FLAG);
        private final Path wave=new Path();
        private Shader sky,rose,violet;
        @Override protected void onBoundsChange(Rect b) {
            float w=b.width(),h=b.height(),d=Math.max(1,Math.min(w,h));
            if(w<=0 || h<=0)return;
            sky=new LinearGradient(0,0,w,h,new int[]{0xffffefed,0xffffe4f2,0xffe6e2ff,0xffdcebff},null,Shader.TileMode.CLAMP);
            rose=new RadialGradient(w,.2f*h,.78f*d,0xa5ff8bb5,0x00ff8bb5,Shader.TileMode.CLAMP);
            violet=new RadialGradient(0,.68f*h,.88f*d,0x85ae91fc,0x00ae91fc,Shader.TileMode.CLAMP);
            wave.reset();wave.moveTo(0,h*.32f);wave.cubicTo(.26f*w,h*.12f,.72f*w,.36f*h,w,h*.16f);
            wave.lineTo(w,h);wave.lineTo(0,h);wave.close();
        }
        @Override public void draw(Canvas c) {
            p.setColor(Color.WHITE);
            p.setShader(sky);c.drawRect(getBounds(),p);
            p.setShader(rose);c.drawRect(getBounds(),p);
            p.setShader(violet);c.drawRect(getBounds(),p);
            p.setShader(null);p.setColor(0x35ffffff);c.drawPath(wave,p);
        }
        @Override public void setAlpha(int a){p.setAlpha(a);}
        @Override public void setColorFilter(ColorFilter f){p.setColorFilter(f);}
        @Override public int getOpacity(){return PixelFormat.OPAQUE;}
    }
    static GradientDrawable surface(View v,int radius,boolean accent) {
        return surface(v,radius,accent,false);
    }
    static GradientDrawable surface(View v,int radius,boolean accent,boolean focused) {
        GradientDrawable g=new GradientDrawable(GradientDrawable.Orientation.TL_BR,
            accent?new int[]{0xffda286e,0xffc81c67,0xff9f2588}
                  :new int[]{0xf4ffffff,0xbffffaff,0xaaffffff});
        g.setCornerRadius(dp(v,radius));
        g.setStroke(Math.max(focused?2:1,dp(v,focused?3:1)),
                focused?(accent?0xffffffff:0xffda286e):(accent?0x66ffffff:0xf0ffffff));
        return g;
    }
    static StateListDrawable surfaceStates(View v,int radius,boolean accent) {
        StateListDrawable states=new StateListDrawable();
        states.addState(new int[]{android.R.attr.state_focused},surface(v,radius,accent,true));
        states.addState(new int[]{-android.R.attr.state_enabled},surface(v,radius,accent,false));
        states.addState(new int[0],surface(v,radius,accent,false));
        return states;
    }
    static void styleCheck(android.widget.CheckBox box) {
        box.setFocusable(true);
        StateListDrawable states=new StateListDrawable();
        states.addState(new int[]{android.R.attr.state_focused},surface(box,14,false,true));
        states.addState(new int[0],new ColorDrawable(0x00000000));
        box.setBackground(states);
        int pad=dp(box,10);
        box.setPadding(pad,dp(box,7),pad,dp(box,7));
        box.setTextSize(16);
        box.setTextColor(INK);
        box.setTypeface(Typeface.create("sans-serif-medium",Typeface.NORMAL));
    }
    static LinearLayout panel(LinearLayout parent,int gap,int padding) {
        LinearLayout box=new LinearLayout(parent.getContext());
        box.setOrientation(LinearLayout.VERTICAL);
        box.setBackground(surface(box,25,false));
        box.setElevation(dp(box,2));
        if(android.os.Build.VERSION.SDK_INT>=28)box.setOutlineSpotShadowColor(0xff826eac);
        int p=dp(box,padding);
        box.setPadding(p,p,p,p);
        LinearLayout.LayoutParams lp=new LinearLayout.LayoutParams(-1,-2);
        lp.topMargin=dp(parent,gap);
        parent.addView(box,lp);
        return box;
    }
    static void style(Button b,boolean primary) {
        b.setAllCaps(false);
        b.setSingleLine(false);
        b.setStateListAnimator(null);
        b.setBackgroundTintList(null);
        b.setFocusable(true);
        b.setBackground(new RippleDrawable(ColorStateList.valueOf(primary?0x50ffffff:0x1aba4684),
                surfaceStates(b,primary?21:18,primary),null));
        b.setTextSize(primary?20:16);
        b.setTextColor(new ColorStateList(new int[][]{{-android.R.attr.state_enabled},{}},
                new int[]{primary?0xafffffff:0x88625874,primary?Color.WHITE:INK}));
        b.setTypeface(Typeface.create("sans-serif-medium",Typeface.NORMAL));
        b.setMinHeight(dp(b,primary?64:56));
        b.setPadding(dp(b,14),dp(b,10),dp(b,14),dp(b,10));
        b.setCompoundDrawablePadding(dp(b,10));
        b.setGravity(Gravity.CENTER);
        if(primary)b.setElevation(dp(b,3));
        if(android.os.Build.VERSION.SDK_INT>=28)b.setOutlineSpotShadowColor(0xffaa3679);
    }
    static void symbol(Button b,int id,int color) {
        b.setCompoundDrawablesRelativeWithIntrinsicBounds(new Symbol(b,id,color),null,null,null);
    }
    static void disclosure(Button b,boolean expanded) {
        b.setCompoundDrawablesRelativeWithIntrinsicBounds(b.getCompoundDrawablesRelative()[0],null,
                new Symbol(b,expanded?UP:DOWN,MUTED),null);
    }
    static final class Symbol extends Drawable {
        final int size,id;
        final Paint p=new Paint(Paint.ANTI_ALIAS_FLAG);
        Symbol(View v,int id,int color) {
            size=dp(v,24);this.id=id;p.setColor(color);p.setStrokeWidth(1.9f);
            p.setStyle(Paint.Style.STROKE);p.setStrokeCap(Paint.Cap.ROUND);p.setStrokeJoin(Paint.Join.ROUND);
        }
        @Override public int getIntrinsicWidth(){return size;}
        @Override public int getIntrinsicHeight(){return size;}
        @Override public void setAlpha(int a){p.setAlpha(a);}
        @Override public void setColorFilter(ColorFilter f){p.setColorFilter(f);}
        @Override public int getOpacity(){return PixelFormat.TRANSLUCENT;}
        @Override public void draw(Canvas c) {
            Rect r=getBounds();c.save();c.translate(r.left,r.top);c.scale(r.width()/24f,r.height()/24f);
            Path t=new Path();
            switch(id){
            case PLAY:
                p.setStyle(Paint.Style.FILL_AND_STROKE);
                t.moveTo(6,4);t.lineTo(20,12);t.lineTo(6,20);t.close();c.drawPath(t,p);break;
            case SLIDERS:
                for(int i=0;i<3;i++){float y=5+7*i,x=i==1?16:8;
                    c.drawLine(3,y,x-2.5f,y,p);c.drawLine(x+2.5f,y,21,y,p);c.drawCircle(x,y,2.4f,p);}break;
            case PAD:
                t.moveTo(7,6);t.lineTo(17,6);t.cubicTo(21,6,24,20,20,20);
                t.quadTo(18,20,15,16);t.lineTo(9,16);t.quadTo(6,20,4,20);
                t.cubicTo(0,20,3,6,7,6);c.drawPath(t,p);
                c.drawLine(6,11,10,11,p);c.drawLine(8,9,8,13,p);c.drawPoint(15,12,p);c.drawPoint(18,10,p);break;
            case DISC:
                c.drawCircle(12,12,9,p);c.drawCircle(12,12,2,p);c.drawArc(6,6,18,18,190,55,false,p);break;
            case SAVE:
                t.moveTo(4,3);t.lineTo(16,3);t.lineTo(21,8);t.lineTo(21,21);t.lineTo(3,21);t.lineTo(3,3);t.close();
                c.drawPath(t,p);c.drawRect(7,13,17,21,p);c.drawLine(8,4,8,8,p);c.drawLine(8,8,15,8,p);break;
            case UPDATE:
                c.drawArc(3,3,21,21,-45,284,false,p);t.moveTo(12,3);t.lineTo(12,14);
                t.moveTo(8,10);t.lineTo(12,14);t.lineTo(16,10);c.drawPath(t,p);break;
            case HELP:
                c.drawCircle(12,12,9,p);t.moveTo(9,9);t.cubicTo(9,5,16,5,15,10);
                t.cubicTo(15,12,12,11,12,14);c.drawPath(t,p);c.drawPoint(12,17,p);break;
            case NEWS:
                c.drawRoundRect(4,3,20,21,2,2,p);c.drawLine(8,8,16,8,p);c.drawLine(8,12,16,12,p);c.drawLine(8,16,13,16,p);break;
            case BUG:
                c.drawOval(7,8,17,21,p);c.drawLine(12,9,12,20,p);c.drawArc(8.5f,4,15.5f,11,180,180,false,p);
                for(int i=0;i<3;i++){float y=11+3.5f*i,o=(i-1)*2;c.drawLine(7.2f,y,3,y+o,p);c.drawLine(16.8f,y,21,y+o,p);}break;
            default:
                if(id==UP)c.rotate(180,12,12);
                t.moveTo(7,10);t.lineTo(12,15);t.lineTo(17,10);c.drawPath(t,p);
            }
            c.restore();
        }
    }

    /** Iridescent vinyl, label and stylus highlights drawn at display density. */
    static final class Record extends View {
        private final Paint p=new Paint(Paint.ANTI_ALIAS_FLAG);
        private final Path star=new Path();
        private final Shader vinyl=new SweepGradient(0,0,new int[]{
            0xff241a46,0xff463363,0xff887bba,0xff382b58,0xff15102f,0xff34244a,
            0xffbd83b7,0xff473567,0xff201633,0xff241a46},null);
        private final Shader label=new LinearGradient(-26,-26,20,22,0xffffb379,0xfff13a8e,Shader.TileMode.CLAMP);
        private final Shader halo=new RadialGradient(0,0,72,new int[]{0x987944bc,0x557252b8,0x007252b8},
                new float[]{0,.73f,1},Shader.TileMode.CLAMP);
        Record(Context c){
            super(c);star.moveTo(0,-10);star.quadTo(1,-1,8,0);star.quadTo(1,1,0,10);
            star.quadTo(-1,1,-8,0);star.quadTo(-1,-1,0,-10);
            setImportantForAccessibility(IMPORTANT_FOR_ACCESSIBILITY_NO);
        }
        private void sparkle(Canvas c,float x,float y,float s,int color){
            c.save();c.translate(x,y);c.scale(s,s);p.setColor(color);c.drawPath(star,p);c.restore();
        }
        @Override protected void onDraw(Canvas c){
            float scale=Math.min(getWidth()/158f,getHeight()/150f);
            c.save();c.translate(getWidth()*.52f,getHeight()*.49f);c.scale(scale,scale);
            p.setShader(halo);c.drawCircle(1,6,72,p);
            p.setShader(vinyl);c.drawCircle(0,0,58,p);p.setShader(null);
            p.setStyle(Paint.Style.STROKE);p.setStrokeWidth(.55f);p.setColor(0x50ffffff);
            for(int i=29;i<57;i+=2)c.drawCircle(0,0,i,p);
            p.setColor(0x99ffffff);p.setStrokeWidth(1.3f);c.drawArc(-57,-57,57,57,181,88,false,p);
            p.setStyle(Paint.Style.FILL);p.setColor(Color.WHITE);p.setShader(label);c.drawCircle(0,0,26,p);p.setShader(null);
            p.setColor(0xfffff5db);c.drawCircle(0,0,7,p);p.setColor(INK);c.drawCircle(0,0,3,p);
            c.rotate(14);p.setColor(0xffcb216d);c.drawOval(-69,24,-51,37,p);
            c.drawRoundRect(-55,-1,-50,31,2,2,p);c.drawRoundRect(-55,-2,-37,5,2,2,p);
            c.rotate(-14);sparkle(c,51,-40,1.35f,0xffffffff);sparkle(c,-54,-46,.9f,0xffd92673);
            sparkle(c,64,26,.76f,0xff8857ce);sparkle(c,-66,-30,.55f,0xfffd9565);
            c.restore();
        }
    }
}
