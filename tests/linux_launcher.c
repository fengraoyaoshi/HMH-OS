/* Exercise the same parser used by the guest without starting any program. */
#include "linux_launcher.inc"
#include <assert.h>

static int parse(const char *filename,const char *package,const char *entry,LinuxLauncher *app)
{
    FILE *fp=tmpfile();
    assert(fp);
    assert(fputs("[Desktop Entry]\nType=Application\n",fp)>=0);
    assert(fputs(entry,fp)>=0);
    rewind(fp);
    int rank=launcher_parse(fp,filename,package,app);
    fclose(fp);
    return rank;
}

int main(void)
{
    LinuxLauncher app;
    assert(parse("write.desktop","write","Exec=writer-ui %U\n",&app)==3);
    assert(!strcmp(app.path,"/usr/bin/writer-ui") && !app.terminal);
    assert(parse("org.project.Editor.desktop","editor",
                 "Exec=\"/usr/bin/editor-gui\" %f\r\n[Desktop Action Quit]\nExec=other\n",&app)==2);
    assert(!strcmp(app.path,"/usr/bin/editor-gui"));
    assert(parse("org.example.View.desktop","view-file","Exec=view-file %F",&app)==1);
    assert(parse("tool.desktop","tool","Exec=tool-2\nTerminal=true\n",&app)==3);
    assert(!strcmp(app.path,"/usr/bin/tool-2") && app.terminal);
    assert(!parse("org.drawing.desktop","draw","Exec=drawing %f\n",&app));
    assert(!parse("tool.desktop","tool","Exec=tool\nHidden=true\n",&app));
    assert(!parse("tool.desktop","tool","Exec=one\nExec=two\n",&app));
    assert(!parse("tool.desktop","tool","[Desktop Action Foo]\nExec=tool\n",&app));
    assert(!parse("tool.desktop","tool","Exec=/bin/sh -c 'bad'\n",&app));
    assert(!parse("tool.desktop","tool","Exec=/usr/bin/../sbin/tool\n",&app));
    assert(!parse("tool.desktop","tool","Exec=tool %U --other\n",&app));
    assert(!parse("tool.desktop","tool","Exec=tool;other\n",&app));
    assert(!parse("tool.desktop","tool","Exec=tool %\n",&app));
    assert(!parse("tool.desktop","tool","Exec=\"unclosed\n",&app));
    assert(!parse("tool.desktop","tool","Exec=env A=B tool\n",&app));
    puts("PASS: desktop IDs, literal launchers, document placeholders and terminal flags");
    return 0;
}
