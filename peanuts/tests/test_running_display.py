"""Running-cap display mitigation and requested FG state, independent of renderer warm-up."""
from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]


class RunningDisplay(unittest.TestCase):
    @unittest.skipUnless(shutil.which('javac') and shutil.which('java'), 'JDK required')
    def test_running_policy_window_changes_and_ui_fg_release(self):
        java = ROOT / 'android/app/src/main/java'
        lsfg = (java / 'dev/nxnative/android/Lsfg.java').read_text()
        push = lsfg[lsfg.index('    static void push(Context c, String titleId) {'):lsfg.rfind('\n}')]
        sources = {
            'android/content/Context.java': 'package android.content; public class Context {public boolean enabled;}',
            'android/app/Activity.java': '''package android.app;
public class Activity extends android.content.Context {
    public final android.view.Window window=new android.view.Window();
    public android.view.Display display;
    public android.view.Window getWindow(){return window;}
    public android.view.Display getDisplay(){return display;}
    public boolean isFinishing(){return false;}
}''',
            'dev/peanuts/Screens.java': '''package dev.peanuts;
public class Screens {public static boolean tv; public static boolean onTv(android.app.Activity a){return tv;}}''',
            'android/view/WindowManager.java': '''package android.view;
public class WindowManager {public static class LayoutParams {public int preferredDisplayModeId;}}''',
            'android/view/Window.java': '''package android.view;
public class Window {
    public final WindowManager.LayoutParams attrs=new WindowManager.LayoutParams();
    public int updates;
    public WindowManager.LayoutParams getAttributes(){return attrs;}
    public void setAttributes(WindowManager.LayoutParams value){updates++;}
}''',
            'android/view/Display.java': '''package android.view;
public class Display {
    final Mode current; final Mode[] supported;
    public Display(Mode current,Mode[] supported){this.current=current;this.supported=supported;}
    public Mode getMode(){return current;} public Mode[] getSupportedModes(){return supported;}
    public static class Mode {
        final int id,width,height; final float hz;
        public Mode(int id,int width,int height,float hz){this.id=id;this.width=width;this.height=height;this.hz=hz;}
        public int getModeId(){return id;} public int getPhysicalWidth(){return width;}
        public int getPhysicalHeight(){return height;} public float getRefreshRate(){return hz;}
    }
}''',
            'dev/nxnative/android/DisplayTest.java': '''package dev.nxnative.android;
import android.content.Context;
import android.app.Activity;
import dev.peanuts.display.RunningDisplayMode;
import dev.peanuts.display.RunningDisplayPolicy;
import dev.peanuts.display.RunningDisplayPolicy.Mode;
class Native {
    static Activity activity; static int calls;
    static void frameGenSet(boolean on,int mult,int target,int flow) {
        if(on && activity!=null && activity.window.attrs.preferredDisplayModeId!=0)
            throw new AssertionError("native enable preceded request release");
        calls++;
    }
}
class Lsfg {
    static boolean on(Context c,String titleId){return c.enabled;}
    static int multiplier(Context c){return 2;}
    static int target(Context c){return 0;}
    static int flow(Context c){return 50;}
'''+push+'''
}
public class DisplayTest {
    static final Mode[] MODES={new Mode(1,1920,1080,120),new Mode(2,1280,720,60),
        new Mode(3,1920,1080,59.83f),new Mode(4,1920,1080,60.00001f)};
    static int mode(String status,int fg){return RunningDisplayPolicy.mode(RunningDisplayPolicy.effectiveCap(status),fg,1920,1080,MODES);}
    static void expect(int actual,int expected){if(actual!=expected)throw new AssertionError(actual+" != "+expected);}
    public static void main(String[] args) {
        expect(mode("120 0 30 30",0),4); // effective fourth field, never the first or a pending preference
        for(String s:new String[]{"30 0 120 120","30 0 60 60","30 0 30 0","0 0 0 30",null,"","bad","30 0 30","0 0 x 30"})expect(mode(s,0),0);
        expect(mode("0 0 30 30",1),0); expect(mode("0 0 30 30",-1),0);
        expect(RunningDisplayPolicy.mode(30,0,1280,720,MODES),2);
        expect(RunningDisplayPolicy.mode(30,0,1600,900,MODES),0);
        expect(RunningDisplayPolicy.mode(30,0,1920,1080,new Mode[]{MODES[0],MODES[1]}),0);
        expect(RunningDisplayPolicy.mode(30,0,1920,1080,new Mode[]{MODES[2]}),3);
        expect(RunningDisplayPolicy.mode(30,0,1920,1080,new Mode[]{new Mode(8,1920,1080,59)}),0);
        expect(RunningDisplayPolicy.mode(30,0,1920,1080,new Mode[0]),0);
        // a cap an engine limiter holds (its bit in the rates field) and one off the panel's refreshes: the fastest mode it falls on
        expect(RunningDisplayPolicy.effectiveCap("45 16 60 0"),45); expect(RunningDisplayPolicy.effectiveCap("45 0 60 0"),0);
        expect(RunningDisplayPolicy.effectiveCap("45 16 60 30"),30); expect(RunningDisplayPolicy.effectiveCap("45 16 0 0"),0);
        // the lower of the frame limit and a cap an engine limiter holds (hle_fpslock.c dm_fps_cap_get): a 45 limit with an engine holding 40 is 40
        expect(RunningDisplayPolicy.effectiveCap("40 8 60 45"),40); expect(RunningDisplayPolicy.effectiveCap("45 16 60 60"),45); expect(RunningDisplayPolicy.effectiveCap("40 0 60 45"),45);
        // the 30 fps rule takes a 30 an engine limiter holds too (frame limit field 0, the cap's bit set): 60 Hz; not without the bit
        expect(mode("30 4 60 0",0),4); expect(mode("30 0 60 0",0),0);
        Mode[] even={new Mode(1,1920,1080,120),new Mode(2,1920,1080,90),new Mode(3,1920,1080,60),new Mode(5,1280,720,90)};
        expect(RunningDisplayPolicy.evenMode(45,0,1920,1080,120,0,0,even),2);
        expect(RunningDisplayPolicy.evenMode(45,0,1920,1080,90,2,0,even),2);   // the request stays once the panel runs it
        expect(RunningDisplayPolicy.evenMode(45,0,1920,1080,90,0,0,even),0);
        expect(RunningDisplayPolicy.evenMode(45,1,1920,1080,120,0,0,even),0);
        expect(RunningDisplayPolicy.evenMode(40,0,1920,1080,120,0,0,even),0);
        expect(RunningDisplayPolicy.evenMode(60,0,1920,1080,120,0,0,even),0);
        expect(RunningDisplayPolicy.evenMode(30,0,1920,1080,120,0,0,even),0);
        // a game at its own 60 (Rhythm Heaven Groove): the fastest even mode below a ceiling (a mode the display did not take)
        expect(RunningDisplayPolicy.contentRate("0 0 60 0"),60); expect(RunningDisplayPolicy.contentRate("45 16 60 0"),45);
        expect(RunningDisplayPolicy.contentRate("45 0 60 0"),60); expect(RunningDisplayPolicy.contentRate("0 0 0 0"),0);
        expect(RunningDisplayPolicy.contentRate(null),0); expect(RunningDisplayPolicy.contentRate("bad"),0);
        expect(RunningDisplayPolicy.evenMode(60,0,1920,1080,90,0,90,even),3);
        expect(RunningDisplayPolicy.evenMode(60,0,1920,1080,60,3,90,even),3);   // kept once the panel runs it
        expect(RunningDisplayPolicy.evenMode(30,0,1920,1080,60,3,90,even),3);   // the game's interval 2 keeps it
        expect(RunningDisplayPolicy.evenMode(30,0,1920,1080,90,2,90,even),0);   // a request at the ceiling is not kept; the panel's 90 shows 30 evenly: none
        expect(RunningDisplayPolicy.evenMode(30,0,1920,1080,90,2,0,even),2);    // without a ceiling 90 Hz is kept for 30
        expect(RunningDisplayPolicy.evenMode(60,0,1920,1080,120,0,120,even),0);
        expect(RunningDisplayPolicy.evenMode(60,0,1920,1080,90,0,0,even),1);    // no peak known: the fastest
        expect(RunningDisplayPolicy.evenMode(45,0,1920,1080,120,0,60,even),0);  // nothing even below the ceiling
        expect(RunningDisplayPolicy.evenMode(45,0,1920,1080,120,0,0,new Mode[]{even[0],even[2]}),0);
        // cap 30 then 60: the 30 rule's 60 Hz request suits 60 too, so it stays (no switch back to the default and on to 120)
        expect(RunningDisplayPolicy.evenMode(60,0,1920,1080,60,3,0,even),3);
        // a game's own 30 on a 144 Hz panel: the fastest mode 30 falls on
        Mode[] fast={new Mode(6,1920,1080,144),new Mode(1,1920,1080,120),new Mode(3,1920,1080,60)};
        expect(RunningDisplayPolicy.evenMode(30,0,1920,1080,144,0,0,fast),1); expect(RunningDisplayPolicy.evenMode(30,0,1920,1080,120,0,0,fast),0);
        // a limit above 60: a panel at least that fast asks nothing; a slower one would drop frames the game still draws, so the fastest mode is asked and kept
        expect(RunningDisplayPolicy.evenMode(90,0,1920,1080,120,0,0,even),0); expect(RunningDisplayPolicy.evenMode(120,0,1920,1080,90,0,0,even),1);
        expect(RunningDisplayPolicy.evenMode(120,0,1920,1080,60,3,0,even),1); expect(RunningDisplayPolicy.evenMode(120,0,1920,1080,120,1,0,even),1);
        expect(RunningDisplayPolicy.evenMode(90,0,1920,1080,60,3,0,even),1); expect(RunningDisplayPolicy.evenMode(90,0,1920,1080,120,1,0,even),1);
        expect(RunningDisplayPolicy.evenMode(120,1,1920,1080,60,0,0,even),0); expect(RunningDisplayPolicy.evenMode(120,0,1920,1080,60,0,120,even),0);
        Activity activity=new Activity();
        android.view.Display.Mode high=new android.view.Display.Mode(1,1920,1080,120);
        activity.display=new android.view.Display(high,new android.view.Display.Mode[]{high,new android.view.Display.Mode(4,1920,1080,60)});
        RunningDisplayMode window=new RunningDisplayMode();
        window.update(activity,"120 0 30 30",0); expect(activity.window.attrs.preferredDisplayModeId,4);
        int updates=activity.window.updates;
        window.update(activity,"120 0 30 30",0); expect(activity.window.updates,updates);
        window.update(activity,"120 0 60 60",0); expect(activity.window.attrs.preferredDisplayModeId,4);   // a 60 limit: the 30 rule's 60 Hz suits 60 too, so it stays (no switch)
        window.update(activity,"120 0 30 30",0);
        window.update(activity,"120 0 30 30",1); expect(activity.window.attrs.preferredDisplayModeId,4);   // a 30 cap at frame generation 2x shows 60: the panel's 60 Hz stays
        // cap 30, then 120: releasing the 60 Hz request left the panel at 60 Hz (AYN Thor), so 120 is asked, and kept once the panel runs it
        android.view.Display.Mode low=new android.view.Display.Mode(4,1920,1080,60);
        window.update(activity,"120 0 30 30",0); activity.display=new android.view.Display(low,new android.view.Display.Mode[]{high,low});
        window.update(activity,"120 0 120 120",0); expect(activity.window.attrs.preferredDisplayModeId,1);
        activity.display=new android.view.Display(high,new android.view.Display.Mode[]{high,low});
        for(int i=0;i<8;i++){window.update(activity,"120 0 120 120",0); expect(activity.window.attrs.preferredDisplayModeId,1);}
        window.update(activity,"120 0 30 30",0); activity.display=null;
        window.update(activity,"120 0 30 30",0); expect(activity.window.attrs.preferredDisplayModeId,0);
        android.view.Display.Mode ninety=new android.view.Display.Mode(2,1920,1080,90);
        activity.display=new android.view.Display(ninety,new android.view.Display.Mode[]{high,ninety,new android.view.Display.Mode(4,1920,1080,60)});
        // a game at its own 60 on a 90 Hz display: the fastest even mode (120) first; a display that does not take it within 4 updates (a peak refresh rate below it)
        // gets the next slower even one (60); one that takes nothing even loses the request
        activity.window.attrs.preferredDisplayModeId=0;
        window.update(activity,"0 0 60 0",0); expect(activity.window.attrs.preferredDisplayModeId,1);
        for(int i=0;i<3;i++){window.update(activity,"0 0 60 0",0); expect(activity.window.attrs.preferredDisplayModeId,1);}
        window.update(activity,"0 0 60 0",0); expect(activity.window.attrs.preferredDisplayModeId,4);
        for(int i=0;i<3;i++){window.update(activity,"0 0 60 0",0); expect(activity.window.attrs.preferredDisplayModeId,4);}
        window.update(activity,"0 0 60 0",0); expect(activity.window.attrs.preferredDisplayModeId,0);
        window.update(activity,"0 0 60 0",0); expect(activity.window.attrs.preferredDisplayModeId,0);
        window.clear(activity); window.update(activity,"0 0 60 0",0); expect(activity.window.attrs.preferredDisplayModeId,1);   // a new start asks the fastest again
        // the step-down does not last: a ceiling is dropped after 60 updates (30 s), then after 120; a new rate starts from the fastest even mode at once
        for(int i=0;i<4;i++) window.update(activity,"0 0 60 0",0);
        expect(activity.window.attrs.preferredDisplayModeId,4);   // 120 not taken: 60
        for(int i=0;i<4;i++) window.update(activity,"0 0 60 0",0);
        expect(activity.window.attrs.preferredDisplayModeId,0);   // 60 not taken either: no request, ceiling 60
        for(int i=0;i<59;i++){window.update(activity,"0 0 60 0",0); expect(activity.window.attrs.preferredDisplayModeId,0);}
        window.update(activity,"0 0 60 0",0); expect(activity.window.attrs.preferredDisplayModeId,1);   // 30 s on: the fastest again
        for(int i=0;i<8;i++) window.update(activity,"0 0 60 0",0);
        expect(activity.window.attrs.preferredDisplayModeId,0);
        for(int i=0;i<119;i++){window.update(activity,"0 0 60 0",0); expect(activity.window.attrs.preferredDisplayModeId,0);}
        window.update(activity,"0 0 60 0",0); expect(activity.window.attrs.preferredDisplayModeId,1);   // then after twice as long
        for(int i=0;i<8;i++) window.update(activity,"0 0 60 0",0);
        window.update(activity,"45 16 60 0",0); expect(activity.window.attrs.preferredDisplayModeId,0);   // a 45 cap on the 90 Hz panel: even already
        window.update(activity,"40 8 60 0",0); expect(activity.window.attrs.preferredDisplayModeId,1);    // a 40 cap: 120 at once, the old ceiling gone
        // cap 30, then 60: one switch (to 60 Hz), and the 60 Hz request stays for 60
        android.view.Display.Mode sixty0=new android.view.Display.Mode(4,1920,1080,60);
        activity.display=new android.view.Display(ninety,new android.view.Display.Mode[]{high,ninety,sixty0}); window.clear(activity);
        window.update(activity,"30 4 60 30",0); expect(activity.window.attrs.preferredDisplayModeId,4);
        activity.display=new android.view.Display(sixty0,new android.view.Display.Mode[]{high,ninety,sixty0});
        for(int i=0;i<6;i++){window.update(activity,"60 32 60 60",0); expect(activity.window.attrs.preferredDisplayModeId,4);}
        // the retry comes back from a slower even mode the panel runs: a 60 fps game under a 90 Hz limit steps down to 60 Hz, and 120 is asked again 30 s on,
        // though the panel's 60 is even and the 60 Hz request would be kept; once the limit is lifted the panel takes 120 and the request stays
        activity.display=new android.view.Display(ninety,new android.view.Display.Mode[]{high,ninety,sixty0}); window.clear(activity);
        window.update(activity,"0 0 60 0",0); expect(activity.window.attrs.preferredDisplayModeId,1);
        for(int i=0;i<3;i++){window.update(activity,"0 0 60 0",0); expect(activity.window.attrs.preferredDisplayModeId,1);}
        window.update(activity,"0 0 60 0",0); expect(activity.window.attrs.preferredDisplayModeId,4);   // 120 not taken: 60
        activity.display=new android.view.Display(sixty0,new android.view.Display.Mode[]{high,ninety,sixty0});
        for(int i=0;i<59;i++){window.update(activity,"0 0 60 0",0); expect(activity.window.attrs.preferredDisplayModeId,4);}
        window.update(activity,"0 0 60 0",0); expect(activity.window.attrs.preferredDisplayModeId,1);   // 30 s on: 120 again
        activity.display=new android.view.Display(high,new android.view.Display.Mode[]{high,ninety,sixty0});
        for(int i=0;i<6;i++){window.update(activity,"0 0 60 0",0); expect(activity.window.attrs.preferredDisplayModeId,1);}
        // a 45 cap the display follows (the tablet's per-app peak at 60 from an earlier 60 Hz request does not hold it): 90 Hz, kept once the panel runs it
        android.view.Display.Mode sixty=new android.view.Display.Mode(4,1920,1080,60);
        activity.display=new android.view.Display(sixty,new android.view.Display.Mode[]{high,ninety,sixty}); window.clear(activity);
        window.update(activity,"45 16 60 0",0); expect(activity.window.attrs.preferredDisplayModeId,2);
        activity.display=new android.view.Display(ninety,new android.view.Display.Mode[]{high,ninety,sixty});
        for(int i=0;i<6;i++){window.update(activity,"45 16 60 0",0); expect(activity.window.attrs.preferredDisplayModeId,2);}
        activity.window.attrs.preferredDisplayModeId=4; window.clear(activity);
        expect(activity.window.attrs.preferredDisplayModeId,0);
        Native.activity=activity; activity.window.attrs.preferredDisplayModeId=4;
        updates=activity.window.updates; Lsfg.push(activity,null); // disabled retains request
        expect(activity.window.updates,updates); expect(activity.window.attrs.preferredDisplayModeId,4);
        activity.enabled=true; Lsfg.push(activity,null); expect(activity.window.updates,updates+1);
        Lsfg.push(activity,null); expect(activity.window.updates,updates+1); // no redundant layout
        Native.activity=null; Context context=new Context(); context.enabled=true; Lsfg.push(context,null);
        expect(Native.calls,4);
        // Play on the TV (#358): 60 Hz when the TV runs 30 or 50 Hz, at its own resolution when it has it, else the largest below; kept while paused
        Mode[] tvModes={new Mode(1,3840,2160,30),new Mode(2,1920,1080,60),new Mode(3,3840,2160,60),new Mode(4,1920,1080,50),new Mode(5,1280,720,60)};
        expect(RunningDisplayPolicy.tvMode(3840,2160,30,tvModes),3);
        expect(RunningDisplayPolicy.tvMode(3840,2160,30,new Mode[]{tvModes[0],tvModes[1],tvModes[4]}),2);
        expect(RunningDisplayPolicy.tvMode(1920,1080,50,tvModes),2);
        for(float hz:new float[]{60,59.94f,120,119.88f,240})expect(RunningDisplayPolicy.tvMode(1920,1080,hz,tvModes),0);
        expect(RunningDisplayPolicy.tvMode(1920,1080,144,new Mode[]{new Mode(6,1920,1080,144),tvModes[1]}),2);
        expect(RunningDisplayPolicy.tvMode(3840,2160,30,new Mode[]{tvModes[0]}),0);
        dev.peanuts.Screens.tv=true;
        Activity tv=new Activity();
        android.view.Display.Mode k30=new android.view.Display.Mode(1,3840,2160,30), p60=new android.view.Display.Mode(2,1920,1080,60);
        tv.display=new android.view.Display(k30,new android.view.Display.Mode[]{k30,p60});
        window.update(tv,"60 0 60 60",0); expect(tv.window.attrs.preferredDisplayModeId,2);
        tv.display=new android.view.Display(p60,new android.view.Display.Mode[]{k30,p60});   // the TV switched: the request stays, no back and forth
        window.update(tv,"60 0 60 60",0); expect(tv.window.attrs.preferredDisplayModeId,2);
        window.clear(tv); expect(tv.window.attrs.preferredDisplayModeId,2);
        window.update(tv,"60 0 60 60",1); expect(tv.window.attrs.preferredDisplayModeId,0);   // frame generation decides its own rate
        // on a TV the even rule does not ask: a 60 fps game on a TV at 50 Hz that lists 120 gets the TV rule's 60 Hz, not 120
        android.view.Display.Mode h50=new android.view.Display.Mode(3,1920,1080,50), h120=new android.view.Display.Mode(5,1920,1080,120);
        tv.display=new android.view.Display(h50,new android.view.Display.Mode[]{h50,p60,h120}); tv.window.attrs.preferredDisplayModeId=0;
        window.update(tv,"0 0 60 0",0); expect(tv.window.attrs.preferredDisplayModeId,2);
        window.update(tv,"45 16 60 0",0); expect(tv.window.attrs.preferredDisplayModeId,2);   // nor for a 45 cap: 90 Hz is not asked of a TV
        tv.display=new android.view.Display(p60,new android.view.Display.Mode[]{k30,p60}); tv.window.attrs.preferredDisplayModeId=0;
        dev.peanuts.Screens.tv=false;
        window.update(tv,"60 0 60 60",0); expect(tv.window.attrs.preferredDisplayModeId,0);
        // frame generation asks for the rate it generates (shownRate, framegenMode): a 45 cap at a 90 fps target on a 144 Hz panel needs 90 Hz; while the
        // panel stays at its default 60 Hz the host has no refresh left for a generated frame and generates nothing
        expect(RunningDisplayPolicy.shownRate(45,1,2,90),90); expect(RunningDisplayPolicy.shownRate(45,1,2,0),90);
        expect(RunningDisplayPolicy.shownRate(60,1,3,0),180); expect(RunningDisplayPolicy.shownRate(30,1,4,0),120);
        expect(RunningDisplayPolicy.shownRate(45,0,2,90),45); expect(RunningDisplayPolicy.shownRate(0,1,2,90),0);
        expect(RunningDisplayPolicy.shownRate(60,1,0,0),120); expect(RunningDisplayPolicy.shownRate(60,1,9,0),240);   // a multiplier from the prefs clamped to 2..4
        Mode[] panel={new Mode(1,1920,1080,120),new Mode(3,1920,1080,60),new Mode(6,1920,1080,90),new Mode(7,1920,1080,144)};
        expect(RunningDisplayPolicy.framegenMode(90,0,1920,1080,60,panel),6);    // 90 on a panel that has 90
        expect(RunningDisplayPolicy.framegenMode(90,6,1920,1080,90,panel),6);    // the panel runs it: the request stays
        expect(RunningDisplayPolicy.framegenMode(120,0,1920,1080,60,panel),1);   // 2x of 60
        expect(RunningDisplayPolicy.framegenMode(180,0,1920,1080,60,panel),0);   // nothing on this panel has room for 180: the panel keeps its own mode
        expect(RunningDisplayPolicy.framegenMode(90,0,1920,1080,144,panel),6);   // 144 shows 90 unevenly (1.6 refreshes): 90 itself
        expect(RunningDisplayPolicy.framegenMode(90,0,1920,1080,60,new Mode[]{new Mode(3,1920,1080,60)}),0);   // a 60 Hz panel has no room: none
        expect(RunningDisplayPolicy.framegenMode(90,0,1920,1080,60,new Mode[]{new Mode(5,1280,720,90)}),0);   // not at another resolution
        expect(RunningDisplayPolicy.framegenMode(0,0,1920,1080,60,panel),0);
        expect(RunningDisplayPolicy.framegenMode(60,0,1920,1080,144,panel),3);   // the exact rate is asked of a 144 Hz panel (120 divides it too, 60 is the rate itself)
        expect(RunningDisplayPolicy.framegenMode(60,0,1920,1080,120,panel),0);   // 120 Hz shows 60 evenly: no switch
        Activity fg=new Activity();
        android.view.Display.Mode p60b=new android.view.Display.Mode(3,1920,1080,60), p90=new android.view.Display.Mode(6,1920,1080,90),
                p144=new android.view.Display.Mode(7,1920,1080,144);
        fg.display=new android.view.Display(p60b,new android.view.Display.Mode[]{p60b,p90,p144});
        window.clear(fg); fg.window.attrs.preferredDisplayModeId=0;
        window.update(fg,"45 16 60 0",1,90,2); expect(fg.window.attrs.preferredDisplayModeId,6);   // the 90 Hz the target needs, not the panel's 60
        fg.display=new android.view.Display(p90,new android.view.Display.Mode[]{p60b,p90,p144});
        for(int i=0;i<6;i++){window.update(fg,"45 16 60 0",1,90,2); expect(fg.window.attrs.preferredDisplayModeId,6);}   // kept, no switch
        window.update(fg,"60 0 60 60",1,0,2); expect(fg.window.attrs.preferredDisplayModeId,7);   // 2x of 60 fps asks 120, which this panel lacks: the slowest mode above (144)
        window.update(fg,"60 0 60 60",0,0,2); expect(fg.window.attrs.preferredDisplayModeId,3);   // frame generation off: the even rule's 60 for 60 fps
        fg.display=new android.view.Display(p60b,new android.view.Display.Mode[]{p60b});
        window.update(fg,"60 0 60 60",1,120,2); expect(fg.window.attrs.preferredDisplayModeId,0);   // a 60 Hz-only panel: released, no request
    }
}
''',
        }
        with tempfile.TemporaryDirectory(prefix='running-display-java-') as td:
            paths = []
            for name, content in sources.items():
                path = Path(td) / name
                path.parent.mkdir(parents=True, exist_ok=True)
                path.write_text(content)
                paths.append(str(path))
            paths += [str(java / 'dev/peanuts/display' / name) for name in ('RunningDisplayMode.java', 'RunningDisplayPolicy.java')]
            subprocess.run(['javac', '-d', td, *paths], check=True)
            subprocess.run(['java', '-cp', td, 'dev.nxnative.android.DisplayTest'], check=True)

    @unittest.skipUnless(shutil.which('cc'), 'C compiler required')
    def test_requested_frame_generation_state_precedes_rendering(self):
        text = (ROOT / 'dm/gfx/vk_android/vka_framegen.c').read_text()
        init = text[text.index('static void settings_init(void) {'):text.index('// PEANUTS: let window display policy')]
        requested = text[text.index('int nxhost_framegen_enabled(void) {'):text.index('void nxhost_framegen_set(')]
        setter = text[text.index('void nxhost_framegen_set('):text.index('int nxhost_framegen_status(')]
        harness = r'''
#include <assert.h>
#include <stdatomic.h>
#include <stdlib.h>
#include <string.h>
static _Atomic int g_on=-1,g_mult=2,g_target,g_flow=75;
static int initial;
static const char *environment(const char *key) {return !strcmp(key,"DM_LSFG") ? initial ? "1" : "0" : NULL;}
#define getenv environment
#define VLOG(...) ((void)0)
'''+init+requested+setter+r'''
int main(void) {
    initial=1;
    assert(nxhost_framegen_enabled()==1); // requested state before renderer initialization
    nxhost_framegen_set(0,2,0,75); assert(nxhost_framegen_enabled()==0);
    nxhost_framegen_set(1,4,120,50); assert(nxhost_framegen_enabled()==1);
    return 0;
}
'''
        self.run_c(harness)

    @unittest.skipUnless(shutil.which('cc'), 'C compiler required')
    def test_frame_generation_waits_only_for_submitted_inputs(self):
        src = (ROOT / 'dm/gfx/vk_android/vka_framegen.c').read_text(encoding='utf-8')
        reuse = src.index('\n', src.index('    }', src.index('if (!F.fr[k].cb)')))
        submit = src.index('\n', src.index('VkResult r = vk.vkQueueSubmit(V.q, 1, &si, F.fr[k].fence)'))
        self.run_c(r'''
#include <assert.h>
#include <stdatomic.h>
#include <vulkan/vulkan_core.h>
static struct { struct { void *held; VkFence fence; int submitted; } fr[1]; struct { int issued; } pacer; int count, warm_streak, prev_ng; } F;
static struct { VkDevice dev; } V;
static int image, next, drops, waits, lost;
static VkResult wait_result;
static VkResult wait_fence(VkDevice dev, ...) { (void)dev; waits++; return wait_result; }
static struct { VkResult (*vkWaitForFences)(VkDevice, ...); } vk = {wait_fence};
#define VRED(...) ((void)0)
#define vka_device_lost(what) (lost++)
static void vka_tex_drop(void *im) { assert(im == (wait_result ? &next : &image)); drops++; }
static int frame(void *im, VkResult r) {
    int k = 0, count = F.count, ng = 1;
    F.count = count + 1;
    F.pacer.issued = F.warm_streak = 1;
''' + src[reuse:src.index('vk.vkResetFences', reuse)] + src[submit:src.index('    { static int last, left;', submit)] + r'''
    return ng;
}
int main(void) {
    assert(!frame(&image, VK_ERROR_OUT_OF_DEVICE_MEMORY));
    assert(drops == 1 && !F.count && !F.warm_streak && !F.pacer.issued);
    assert(frame(&image, VK_SUCCESS) && !waits && F.count == 1 && drops == 1);
    wait_result = VK_ERROR_OUT_OF_HOST_MEMORY;
    assert(!frame(&next, VK_SUCCESS));
    assert(waits == 1 && drops == 2 && F.count == 1 && F.fr[0].held == &image);
    wait_result = VK_SUCCESS;
    assert(frame(&image, VK_SUCCESS) && waits == 2 && drops == 3);
    assert(!frame(&image, VK_ERROR_DEVICE_LOST) && lost == 1);
    return 0;
}
''')

    def run_c(self, harness):
        with tempfile.TemporaryDirectory(prefix='running-display-fg-') as td:
            source, exe = Path(td) / 'requested.c', Path(td) / 'requested'
            source.write_text(harness)
            compiled = subprocess.run(['cc', '-std=c11', '-Wall', '-Wextra', '-Werror', '-I', str(ROOT / 'dm/third_party/vulkan-headers/include'),
                                       str(source), '-o', str(exe)], capture_output=True, text=True)
            self.assertEqual(compiled.returncode, 0, compiled.stderr)
            subprocess.run([str(exe)], check=True)


if __name__ == '__main__':
    unittest.main()
