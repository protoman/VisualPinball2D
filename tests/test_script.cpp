// SPDX-License-Identifier: GPL-2.0-or-later WITH AdditionRef-PinMAME-linking-exception
#include <cmath>
#include <cstdio>
#include <fstream>
#include "game.hpp"

static int failures = 0;
#define CHECK(x) \
    do { if (!(x)) { std::printf("%s:%d failed: %s\n", __FILE__, __LINE__, #x); ++failures; } } while (0)

static Item item(ItemType type, const char* name, float x, float y) {
    Item it;
    it.type = type;
    it.name = name;
    it.center = {x, y};
    it.radius = 25;
    return it;
}

int main() {
    Table t;
    t.right = 1000;
    t.bottom = 2000;
    t.items = {item(ItemType::Kicker, "Source", 500, 200), item(ItemType::Kicker, "Drain", 500, 1900),
               item(ItemType::Trigger, "Lane", 500, 700), item(ItemType::Light, "L1", 100, 100),
               item(ItemType::Timer, "Clock", 0, 0), item(ItemType::Bumper, "Bump", 500, 1200)};
    t.items[5].radius = 45;
    t.collections = {{"Lamps", {"L1"}, false}};
    t.script = R"vbs(
Option Explicit
Dim made, lanes, drains, ticks, bumps, keys, lamp
Sub Table1_Init
  Source.CreateBall
  made = 1
  Source.Kick 180, 3
  For Each lamp In Lamps: lamp.State = 1: Next
End Sub
Sub Lane_Hit: lanes = lanes + 1: ActiveBall.VelX = 0: End Sub
Sub Drain_Hit
  drains = drains + 1
  Me.DestroyBall
End Sub
Sub Bump_Hit
  bumps = bumps + 1
  Me.TimerInterval = 20 : Me.TimerEnabled = 1
  L1.State = 0
End Sub
Sub Bump_Timer: Me.TimerEnabled = 0: L1.State = 1: End Sub
Sub Clock_Timer: ticks = ticks + 1: Clock.Unknown3dThing = 5: End Sub
Sub Table1_KeyDown(ByVal code)
  If code = LeftFlipperKey Then keys = keys + 1
End Sub
)vbs";
    t.items[4].timerEnabled = true;
    t.items[4].timerInterval = 100;

    Game game(t);
    CHECK(game.evaluate("made") == 1);
    CHECK(game.lit(3));
    CHECK(game.physics().balls().size() == 1);
    game.key(Key::LeftFlipper, true);
    for (int i = 0; i < 6000; ++i) game.step();
    CHECK(game.evaluate("keys") == 1);
    CHECK(game.evaluate("lanes") >= 1);
    CHECK(game.evaluate("bumps") >= 1);
    CHECK(game.evaluate("ticks") == 60);
    CHECK(game.lit(3));
    CHECK(game.scriptErrors() == 0);
    std::printf("balls left %zu, drains %g, bumps %g\n", game.physics().balls().size(),
                game.evaluate("drains"), game.evaluate("bumps"));

    // A lamp in state 2 blinks as its pattern says, and a moved model is noticed.
    {
        Table b;
        b.right = 1000;
        b.bottom = 2000;
        b.items = {item(ItemType::Light, "L1", 100, 100), item(ItemType::Primitive, "Toy", 500, 500),
                   item(ItemType::Flipper, "Flip", 300, 1800)};
        b.script = R"vbs(
Sub Table1_Init
  L1.BlinkPattern = "10": L1.BlinkInterval = 100: L1.State = 2
  Toy.RotZ = 30: Toy.TransY = -5
  Flip.Strength = 1000: Flip.Strength = 3000: Flip.Strength = 900
End Sub
)vbs";
        Game g(b);
        int changes = 0;
        bool was = g.lit(0);
        for (int i = 0; i < 1000; ++i) {
            g.step();
            if (g.lit(0) != was) ++changes, was = !was;
        }
        CHECK(changes >= 9 && changes <= 11);
        CHECK(g.moves(1) == 2);
        Item posed = b.items[1];
        g.pose(posed, 1);
        CHECK(posed.rotTra[2] == 30 && posed.rotTra[4] == -5);
        CHECK(g.evaluate("Flip.Strength") == 3000);  // the full strength counts
        CHECK(g.scriptErrors() == 0);
    }

    // What a script can do to the physics and to how parts look.
    {
        Table c;
        c.right = 1000;
        c.bottom = 2000;
        c.items = {item(ItemType::Gate, "Flap", 500, 500), item(ItemType::Primitive, "Toy", 500, 500),
                   item(ItemType::Flasher, "Glare", 100, 100)};
        c.items[1].material = "Plastic";
        c.script = R"vbs(
Sub Table1_Init
  Flap.Open = True
  UpdateMaterial "plastic",0,0,0,0,0,0,0.5,0,0,0,False,True,0,0,0,0
  Toy.BlendDisableLighting = 2
  Glare.Opacity = 40
End Sub
)vbs";
        Game g(c);
        CHECK(g.physics().open(0));
        CHECK(g.swing(0) == 90);
        CHECK(g.look(1).opacity == 0.5f);
        CHECK(g.look(1).glow > 0);
        CHECK(std::fabs(g.flash(2).strength - 0.4f) < 0.01f);
        CHECK(g.scriptErrors() == 0);
    }

    // Script features helper scripts rely on, and the things a table must not do.
    Table u;
    u.right = 1000;
    u.bottom = 2000;
    u.items = {item(ItemType::Kicker, "Source", 500, 200)};
    u.script = R"vbs(
ExecuteGlobal GetTextFile("controller.vbs")
LoadEM
Dim kind, sound, files, shell, words, o, made, wrote
kind = (TypeName(Source) = "Kicker") And (Source.Name = "Source")
sound = (SoundFX("x", DOFFlippers) = "x")
files = 0: shell = 0
On Error Resume Next
made = 0: wrote = 0
Set o = CreateObject("Scripting.FileSystemObject")
If Err.Number = 0 Then made = 1
files = o.FileExists("/etc/passwd") Or o.FolderExists("/etc")
Dim out: Set out = o.CreateTextFile("vbs_must_not_exist.txt", True)
out.WriteLine "x": out.Close
If Err.Number = 0 Then wrote = 1
Err.Clear
Dim back: back = ""
If o.FileExists("vbs_must_not_exist.txt") Then back = o.OpenTextFile("vbs_must_not_exist.txt", 1).ReadLine
Set o = Nothing: Set o = CreateObject("WScript.Shell"): If Not o Is Nothing Then shell = 1
Err.Clear
Set words = CreateObject("Scripting.Dictionary")
words.Add "a", 1
)vbs";
    Game helpers(u);
    CHECK(helpers.evaluate("kind") != 0);
    CHECK(helpers.evaluate("sound") != 0);
    CHECK(helpers.evaluate("made") == 1);
    CHECK(helpers.evaluate("wrote") == 1);
    CHECK(helpers.evaluate("files") == 0);
    CHECK(helpers.evaluate("back = \"x\"") != 0);  // kept in memory only
    CHECK(!std::ifstream("vbs_must_not_exist.txt"));
    CHECK(helpers.evaluate("shell") == 0);
    CHECK(helpers.evaluate("words.Count") == 1);

    {  // the displays a script draws on: animations, and UltraDMD's scenes
        Table d;
        d.right = 1000;
        d.bottom = 2000;
        d.script = R"vbs(
Dim flex, word, fx, seq, ultra
Sub Table1_Init
  Set flex = CreateObject("FlexDMD.FlexDMD")
  flex.Run = True
  Set word = flex.NewGroup("word")
  flex.Stage.AddActor word
  Set fx = word.ActionFactory
  Set seq = fx.Sequence()
  seq.Add fx.Wait(0.1)
  seq.Add fx.MoveTo(20, 8, 0.1)
  seq.Add fx.Show(False)
  word.AddAction seq
End Sub
Sub Ultra_Start
  flex.Run = False
  Set ultra = CreateObject("UltraDMD.DMDObject")
  ultra.Init
  ultra.DisplayScoreboard 1, 1, 500, 0, 0, 0, "BALL 1", ""
  ultra.DisplayScene00 "", "JACKPOT", 15, "100", 15, 14, 50, 14
End Sub
Sub Everything
  Dim g, l, f, i, a, m, id
  Set g = flex.NewGroup("g")
  flex.Stage.AddActor g
  Set f = flex.NewFont("f5by7", 255, 0, 1)
  Set l = flex.NewLabel("l", f, "HELLO")
  g.AddActor l
  g.Clip = True : g.ClearBackground = True : g.FillParent = False : g.SetSize 64, 16
  l.Alignment = 4 : l.AutoPack = True : l.Pack : l.Name = "l2"
  i = l.PrefWidth + l.PrefHeight + g.ChildCount
  If Not g.HasChild("l2") Then Err.Raise 5
  Set i = flex.NewImage("i", "none.png")
  i.Scaling = 0 : i.Alignment = 2 : i.Paused = True : i.PlaySpeed = 2 : i.Seek 1 : a = i.Length
  Set a = g.ActionFactory
  Set m = a.MoveTo(3, 4, 0.01) : m.Ease = 5
  l.AddAction a.Delayed(0.01, m)
  i.AddAction a.AddTo(g)
  i.AddAction a.Seek(0)
  l.ClearActions : l.Remove
  flex.LockRenderThread : flex.UnlockRenderThread
  flex.RenderMode = 2 : flex.ProjectFolder = "./x" : flex.Clear = True : id = flex.Version + flex.RuntimeVersion
  Dim u : Set u = flex.NewUltraDMD()
  u.LoadSetup : u.SetProjectFolder "x" : u.SetVideoStretchMode 2
  u.SetVisibleVirtualDMD False : u.SetFlipY False : id = u.GetBuildNumber()
  id = u.RegisterVideo(0, True, "a.gif") : id = u.CreateAnimationFromImages(10, True, "a.png,b.png")
  u.DisplayScene00ExWithId "one", False, id, "A", 15, -1, "B", 15, -1, 0, 100, 2
  u.ModifyScene00Ex "one", "C", "D", 200 : u.ModifyScene00 "one", "E", "F"
  u.CancelRenderingWithId "one"
  u.DisplayScene01 "two", "", "T", 15, 5, 6, 100, 9
  u.ScrollingCredits "", "a|b|c", 15, 14, 100, 14
  u.DisplayVersionInfo
  u.DisplayText "Z", 15, -1
  u.SetScoreboardBackgroundImage "", 15, 4
End Sub
)vbs";
        Game g(d);
        const FlexScreen* screen = g.screen();
        CHECK(screen && screen->stage.children.size() == 1);
        const FlexActor& word = *screen->stage.children[0];
        for (int i = 0; i < 50; ++i) g.step();
        CHECK(word.x == 0 && word.visible);
        for (int i = 0; i < 300; ++i) g.step();
        CHECK(word.x == 20 && word.y == 8 && !word.visible);
        g.evaluate("Ultra_Start()");
        screen = g.screen();
        const auto shown = [&g] { return g.screen()->stage.children.at(0)->children; };
        CHECK(screen && shown().size() == 2 && shown()[0]->text == "JACKPOT");
        for (int i = 0; i < 100; ++i) g.step();
        CHECK(shown().size() == 2 && shown()[0]->text == "500");
        CHECK(g.evaluate("ultra.IsRendering()") == 0);
        g.evaluate("Everything()");
        for (int i = 0; i < 6000; ++i) g.step();
        CHECK(g.scriptErrors() == 0);
    }
    {  // tables without a game of their own get three balls and a score
        Table g;
        g.right = 1000;
        g.bottom = 2000;
        g.items = {item(ItemType::Bumper, "Bump", 440, 600), item(ItemType::Kicker, "Drain", 500, 1900),
                   item(ItemType::Kicker, "Serve", 500, 300)};
        g.items[0].radius = 45;
        g.items[1].radius = 600;  // catches every ball
        g.script = R"vbs(
Sub Table1_Init: Serve.CreateBall: Serve.Kick 180, 3: End Sub
Sub Drain_Hit: Drain.DestroyBall: Serve.CreateBall: Serve.Kick 180, 3: End Sub
)vbs";
        Game play(g);
        CHECK(play.houseRules() && play.ball() == 1 && play.score() == 0);
        for (int i = 0; i < 60000 && !play.over(); ++i) play.step();
        CHECK(play.over());
        CHECK(play.score() > 0);
        CHECK(play.physics().balls().empty());
    }
    {  // tables with a start key run their own game and write their own score
        Table g;
        g.right = 1000;
        g.bottom = 2000;
        g.items = {item(ItemType::TextBox, "Board", 0, 0), item(ItemType::Reel, "Reel1", 0, 0)};
        g.script = R"vbs(
Sub Table1_KeyDown(ByVal code)
  If code = AddCreditKey Then Board.Text = "CREDITS 1"
  If code = StartGameKey Then Reel1.AddValue 250
End Sub
)vbs";
        Game own(g);
        CHECK(!own.houseRules());
        own.key(Key::Coin, true);
        own.key(Key::Start, true);
        const auto lines = own.display();
        CHECK(lines.size() == 3 && lines[0] == "250" && lines[1] == "CREDITS 1");
        CHECK(lines.size() == 3 && lines[2] == "GET READY");  // no ball served yet
    }

    {  // sound requests reach the player with their arguments
        Table g;
        g.right = 1000;
        g.bottom = 2000;
        g.script = R"vbs(
PlaySound "Bell"
PlaySound "Roll", -1, 0.5, -1, 0, 0, 1, 0
StopSound "Roll"
)vbs";
        Game noisy(g);
        const auto r = noisy.takeSounds();
        CHECK(r.size() == 3);
        if (r.size() == 3) {
            CHECK(r[0].name == "bell" && r[0].loops == 0 && r[0].volume == 1);
            CHECK(r[1].loops == -1 && r[1].volume == 0.5f && r[1].pan == -1 && r[1].reuse && !r[1].restart);
            CHECK(r[2].stop && r[2].name == "roll");
        }
        CHECK(noisy.takeSounds().empty());
    }
    if (!failures) std::printf("script: all checks passed\n");
    // What a table saves is there the next time, and it still reaches no file
    // of its own naming.
    Table v;
    v.right = 1000;
    v.bottom = 2000;
    v.items = {item(ItemType::Kicker, "Source", 500, 200)};
    v.script = R"vbs(
Option Explicit
Dim old, line, fs, out
Sub Table1_Init
  old = LoadValue("t", "best")
  If old = "" Then old = 0
  Set fs = CreateObject("Scripting.FileSystemObject")
  line = ""
  If fs.FileExists(UserDirectory & "hs.txt") Then line = fs.OpenTextFile("hs.txt", 1).ReadLine
  line = line = "1234"
End Sub
Sub Table1_Exit
  SaveValue "t", "best", 42
  If fs.FolderExists(UserDirectory) Then
    Set out = fs.CreateTextFile(UserDirectory & "hs.txt", True)
    out.WriteLine "1234": out.Close
  End If
End Sub
)vbs";
    const char* kept = "test_save.sav";
    std::remove(kept);
    {
        Game first(v, true, kept);
        CHECK(first.evaluate("old") == 0);
        CHECK(first.evaluate("line") == 0);
    }
    {
        Game second(v, true, kept);
        CHECK(second.evaluate("old") == 42);
        CHECK(second.evaluate("line") != 0);
        CHECK(second.scriptErrors() == 0);
    }
    CHECK(!std::ifstream("hs.txt"));
    std::remove(kept);

    Save scores;
    CHECK(scores.record(100));
    CHECK(!scores.record(50));
    CHECK(scores.record(200));
    for (int i = 0; i < 10; ++i) scores.record(10);
    Save read;
    read.parse(scores.text());
    CHECK(read.scores.size() == Save::kScores && read.scores[0] == 200 && read.scores[1] == 100);
    read.parse("F 5 999999999\nrubbish");
    CHECK(read.files.empty());

    return failures ? 1 : 0;
}
