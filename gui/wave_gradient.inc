/* Opaque linear gradients, 2..4 color stops. Angles are in tenths of a
 * degree, clockwise from north. Corner keywords depend on the box aspect
 * ratio and must be resolved at paint time, not during style compilation. */
static int gradient_direction(const char *s,int *angle)
{
    static const struct {const char *name;int value;} sides[]={
        {"to bottom",1800},{"to right",900},{"to left",2700},{"to top",0},
        {"to top right",-1},{"to right top",-1},{"to bottom right",-2},
        {"to right bottom",-2},{"to bottom left",-3},{"to left bottom",-3},
        {"to top left",-4},{"to left top",-4},{NULL,0}
    };
    for(int i=0;sides[i].name;i++)
        if(!strcmp(s,sides[i].name)) {*angle=sides[i].value;return 1;}
    char *end;
    double number=strtod(s,&end);
    if(s==end || !isfinite(number) || fabs(number)>1000000) return 0;
    double degrees;
    if(!strcmp(end,"deg") || (!*end && number==0)) degrees=number;
    else if(!strcmp(end,"turn")) degrees=number*360;
    else if(!strcmp(end,"rad")) degrees=number*(180.0/3.141592653589793);
    else return 0;
    *angle=((int)lround(fmod(degrees,360.0)*10)+3600)%3600;
    return 1;
}
static int parse_gradient(char *s,WGradient *g)
{
    if(strncmp(s,"linear-gradient(",16)) return 0;
    s+=16;
    size_t len=strlen(s);
    if(!len || s[len-1]!=')') return 0;
    s[len-1]=0;
    g->angle=1800;
    int pos[4]={-1,-1,-1,-1};
    for(int part=0;part<5;part++) {
        char *piece=s;
        int nested=0;
        while(*s) {
            if(*s=='(') ++nested;
            else if(*s==')' && --nested<0) return 0;
            if(!nested && *s==',') break;
            ++s;
        }
        if(nested) return 0;
        int more=*s!=0;
        if(more) *s++=0;
        piece=trim(piece);
        if(part==0 && more && gradient_direction(piece,&g->angle)) continue;
        int i=g->count;
        if(i>=4 || !*piece || !strncmp(piece,"rgba(",5)) return 0;
        char *end;
        if(!strncmp(piece,"rgb(",4)) {
            end=strchr(piece,')');
            if(!end) return 0;
            end++;
        } else end=piece+strcspn(piece," \r\t\n");
        if(*end) {
            *end++=0;end=trim(end);
            char *after;
            double pct=strtod(end,&after);
            if(end==after || strcmp(after,"%") || !isfinite(pct) || pct<0 || pct>100) return 0;
            pos[i]=(int)lround(pct*100);
        }
        if(*piece=='#' && strlen(piece)!=4 && strlen(piece)!=7) return 0;
        int rgb=color(piece);
        if(rgb==INVALID || rgb==WAVE_TRANSPARENT) return 0;
        g->color[g->count++]=(unsigned)rgb;
        if(!more) break;
        if(part==4) return 0;
    }
    int n=g->count;
    if(n<2) return 0;
    if(pos[0]<0) pos[0]=0;
    if(pos[n-1]<0) pos[n-1]=10000;
    for(int i=1,last=0;i<n;i++) {
        if(pos[i]<0) continue;
        if(pos[i]<pos[last]) pos[i]=pos[last];
        for(int j=last+1;j<i;j++) pos[j]=pos[last]+(pos[i]-pos[last])*(j-last)/(i-last);
        last=i;
    }
    for(int i=0;i<n;i++) g->stop[i]=(unsigned short)pos[i];
    return 1;
}
static void add_gradient(WDocument *d,Decl **tail,char *s)
{
    WGradient gradient={0};
    if(strcmp(s,"none") && !parse_gradient(s,&gradient)) return;
    GridSlot *slot=d->recycle_grid;
    if(slot) d->recycle_grid=slot->next;
    else slot=wave_alloc(d,sizeof *slot);
    if(!slot) return;
    slot->gradient=gradient;
    Decl *a=add(d,tail,GRADIENT,0);
    if(a) a->gradient=&slot->gradient;
}
