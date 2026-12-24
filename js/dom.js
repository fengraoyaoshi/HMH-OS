/* Wave's deliberately small document and media API. Evaluated once inside
 * the isolated QuickJS process. The WM brokers same-origin GET requests. */
((seed, emit, fragment) => {
    "use strict";
    const nodes = [], timers = new Map();
    const TEXT=0, CLS=1, STYLE=2, HIDDEN=3, SRC=4, POSTER=5, VALUE=6;
    const PLAY=7, PAUSE=8, SEEK=9, VOLUME=10, MUTE=11, TITLE=12, LISTEN=13;
    const CREATE=14, ATTACH=15, REMOVE=16, HREF=17, ID=18, SHEET=19, LANG=20, DIR=21, FETCH=22;
    let nextTimer = 1, now = 0;
    const clamp = (v,a,b) => Math.max(a,Math.min(b,+v || 0));
    function listeners(obj,index) {
        const events = new Map();
        obj.addEventListener = function(type,fn) {
            if (typeof fn !== "function") return;
            if (!events.has(type)) events.set(type,new Set());
            events.get(type).add(fn);
            if (type !== "DOMContentLoaded" && type !== "load") emit(LISTEN,index,type);
        };
        obj.removeEventListener = (type,fn) => events.get(type)?.delete(fn);
        obj.dispatchEvent = function(event) {
            event.target ??= this;
            event.currentTarget = this;
            event.preventDefault ??= () => {event.defaultPrevented=true;};
            const inline=this["on"+event.type];
            if (typeof inline === "function" && inline.call(this,event) === false) event.preventDefault();
            for (const fn of events.get(event.type) || []) fn.call(this,event);
            return !event.defaultPrevented;
        };
    }
    function classes(el) {
        const read=()=>new Set(el.className.split(/\s+/).filter(Boolean));
        function change(fn) {
            const list=read(), result=fn(list);
            el.className=[...list].join(" ");
            return result;
        }
        return {
            contains: x=>read().has(x),
            add: (...args)=>change(s=>args.forEach(x=>s.add(x))),
            remove: (...args)=>change(s=>args.forEach(x=>s.delete(x))),
            toggle: (x,force)=>change(s=>{
                const on=force === undefined?!s.has(x):!!force;
                if(on) s.add(x); else s.delete(x);
                return on;
            })
        };
    }
    function matches(el,selector) {
        if (selector==="*") return true;
        if (!/^[\w.#-]+$/.test(selector)) return false;
        return (selector.match(/[.#]?[\w-]+/g)||[]).every(test=>
            test[0]==="#"?el.id===test.slice(1):test[0]==="."?
            el.classList.contains(test.slice(1)):el.localName===test.toLowerCase());
    }
    function queries(obj,all) {
        obj.querySelectorAll=s=>all().filter(el=>matches(el,String(s)));
        obj.querySelector=s=>obj.querySelectorAll(s)[0]??null;
        obj.getElementsByClassName=c=>obj.querySelectorAll("."+c);
        obj.getElementsByTagName=t=>obj.querySelectorAll(t);
    }
    const elements = parent => {
        const list=[];
        function walk(p) {
            for(const el of p._children) if(el.nodeType===1) {
                list.push(el);
                walk(el);
            }
        }
        walk(parent);
        return list;
    };
    function create(tag) {
        tag=String(tag).toLowerCase();
        if(!/^(?:#text|a|abbr|article|aside|b|blockquote|br|button|center|code|div|em|figure|figcaption|footer|h[1-6]|header|hr|i|li|main|mark|nav|ol|p|pre|section|small|span|strong|sub|sup|ul|u|img|video|audio|canvas|label|input|table|tr|td|th)$/.test(tag))
            tag="span";
        const index=nodes.length;
        if(!emit(CREATE,index,tag)) throw new RangeError("Wave document limit");
        const el=new Element(index,[-1,tag,...Array(12).fill("")]);
        nodes.push(el);
        return el;
    }
    function insert(parent,child,before) {
        if(!(child instanceof Element)) child=document.createTextNode(String(child));
        if(child===before) return child;
        if(before && before.parentNode!==parent) throw new TypeError("Unknown insertion point");
        for(let n=parent;n;n=n.parentNode) if(n===child) throw new TypeError("Cyclic DOM");
        if(!emit(ATTACH,child._idx,parent._idx+" "+(before?before._idx:-1)))
            throw new RangeError("Wave document limit");
        child._detach();
        const at=before?parent._children.indexOf(before):parent._children.length;
        parent._children.splice(at,0,child);
        child.parentNode=child.parentElement=parent;
        return child;
    }
    function adjacent(base,where,html) {
        const inner=where==="afterbegin" || where==="beforeend";
        const parent=inner?base:base.parentNode;
        if(!parent) return;
        const before=where==="afterbegin"?base.firstChild:where==="beforebegin"?base:
                     where==="afterend"?base.nextSibling:null;
        html=String(html);
        if(html.length>16384) throw new RangeError("Wave fragment limit");
        const rows=fragment(html);
        if(!rows) return;
        const made=[];
        for(const row of rows) {
            const [p,tag,text,id,cls,src,style,value,href,lang,dir,poster,hidden,width,height]=row;
            const el=create(tag);
            made.push(el);
            if(id) el.id=id;
            if(cls) el.className=cls;
            if(text) el.textContent=text;
            if(src) el.src=src;
            if(style) el.style.cssText=style;
            if(value) el.value=value;
            if(href) el.href=href;
            if(lang) el.lang=lang;
            if(dir) el.dir=dir;
            if(poster) el.poster=poster;
            if(tag==="canvas" && width) el.width=width;
            if(tag==="canvas" && height) el.height=height;
            if(hidden) el.hidden=true;
            if(p<0) insert(parent,el,before);
            else made[p].appendChild(el);
        }
    }
    /* Canvas commands carry values, never pointers to the WM framebuffer.
     * Reuse the vector rasterizer's path syntax and a bounded state stack. */
    const CANVAS=23, RATE=24;
    const fixed=v=>Math.round(clamp(v,-65536,65536)*1000)/1000;
    const coords=values=>values.map(fixed).join(" ");
    class Context2D {
        constructor(canvas) {
            this.canvas=canvas;
            this._reset();
        }
        _reset() {
            this.fillStyle=this.strokeStyle="#000";
            this.font="10px sans-serif";this.textAlign="start";this.textBaseline="alphabetic";
            this.lineWidth=this.globalAlpha=1;
            this.resetTransform();this.beginPath();this._stack=[];
        }
        _send(op,color,value) {
            color=String(color).replace(/\s/g,"");
            let alpha=clamp(this.globalAlpha,0,1);
            const rgba=/^rgba\((\d+),(\d+),(\d+),([\d.]+)\)$/i.exec(color);
            if(rgba) {color="rgb("+rgba.slice(1,4).join(",")+")";alpha*=clamp(rgba[4],0,1);}
            const v=op+" "+color+" "+fixed(alpha)+" "+coords(this._m)+" "+value;
            if(v.length<=2000) emit(CANVAS,this.canvas._idx,v);
        }
        save() {
            if(this._stack.length<20) this._stack.push({fillStyle:this.fillStyle,
                strokeStyle:this.strokeStyle,lineWidth:this.lineWidth,globalAlpha:this.globalAlpha,
                textAlign:this.textAlign,textBaseline:this.textBaseline,font:this.font,_m:this._m.slice()});
        }
        restore() {if(this._stack.length) Object.assign(this,this._stack.pop());}
        resetTransform() {this._m=[1,0,0,1,0,0];}
        setTransform(a,b,c,d,e,f) {
            if(typeof a==="object") ({a=1,b=0,c=0,d=1,e=0,f=0}=a);
            this._m=[a,b,c,d,e,f].map(Number);
        }
        transform(a,b,c,d,e,f) {
            const [x,y,u,v,i,j]=this._m;
            this._m=[x*a+u*b,y*a+v*b,x*c+u*d,y*c+v*d,x*e+u*f+i,y*e+v*f+j];
        }
        translate(x,y) {this.transform(1,0,0,1,x,y);}
        scale(x,y) {this.transform(x,0,0,y,0,0);}
        rotate(rad) {let a=Math.cos(rad),b=Math.sin(rad);this.transform(a,b,-b,a,0,0);}
        beginPath() {this._path="";}
        _add(part) {if(this._path.length<1870)this._path+=part;}
        closePath() {if(this._path)this._add("Z");}
        moveTo(x,y) {this._add("M"+coords([x,y]));}
        lineTo(x,y) {this._add((this._path?"L":"M")+coords([x,y]));}
        bezierCurveTo(...p) {this._add("C"+coords(p));}
        quadraticCurveTo(...p) {this._add("Q"+coords(p));}
        ellipse(x,y,rx,ry,rotation,start,end,ccw=false) {
            const full=2*Math.PI;
            if(![x,y,rx,ry,rotation,start,end].every(Number.isFinite) || rx<0 || ry<0) return;
            let sweep=(ccw?-1:1)*(end-start);
            if(sweep<0) sweep=(sweep%full+full)%full;
            sweep=Math.min(sweep,full)*(ccw?-1:1);
            const seg=Math.ceil(Math.abs(sweep)/Math.PI),a=Math.cos(rotation),b=Math.sin(rotation);
            const point=t=>[x+a*rx*Math.cos(t)-b*ry*Math.sin(t),y+b*rx*Math.cos(t)+a*ry*Math.sin(t)];
            this.lineTo(...point(start));
            for(let i=1;i<=seg;i++) this._add("A"+coords([rx,ry,rotation*180/Math.PI,0,ccw?0:1,
                ...point(start+sweep*i/seg)]));
        }
        arc(x,y,r,start,end,ccw) {this.ellipse(x,y,r,r,0,start,end,ccw);}
        _rect(x,y,w,h) {
            return "M"+coords([x,y])+"h"+fixed(w)+"v"+fixed(h)+"h"+fixed(-w)+"Z";
        }
        rect(x,y,w,h) {this._add(this._rect(x,y,w,h));}
        fill(rule) {this._send("F",this.fillStyle,(rule==="evenodd"?1:0)+" "+this._path);}
        stroke() {this._send("S",this.strokeStyle,fixed(this.lineWidth)+" "+this._path);}
        fillRect(...p) {this._send("F",this.fillStyle,"0 "+this._rect(...p));}
        strokeRect(...p) {this._send("S",this.strokeStyle,fixed(this.lineWidth)+" "+this._rect(...p));}
        clearRect(x,y,w,h) {
            const [a,b,c,d,e,f]=this._m;
            if(!b&&!c) emit(CANVAS,this.canvas._idx,"C "+coords([a*x+e,d*y+f,w*a,h*d]));
        }
        _size() {return +(String(this.font).match(/([\d.]+)px/)||[0,10])[1];}
        measureText(text) {
            const size=this._size();
            return {width:Array.from(String(text)).reduce((a,c)=>a+(c.charCodeAt(0)<256 ? .56 : 1)*size,0)};
        }
        fillText(text,x,y) {
            const size=this._size(),align=this.textAlign==="center"?1:/right|end/.test(this.textAlign)?2:0;
            if(this.textBaseline==="top") y+=size;
            if(this.textBaseline==="middle") y+=size*.5;
            this._send("T",this.fillStyle,coords([size,x,y,align,/bold|[6-9]00/.test(this.font)?1:0])+" "+String(text));
        }
    }
    class Element {
        constructor(index,row) {
            const [parent,tag,id,cls,text,src,style,clickHandler,title,value,href,hidden,lang,dir]=row;
            this._idx=index;
            this._width=clamp(parseInt(row[14],10)||300,1,4096);
            this._height=clamp(parseInt(row[15],10)||150,1,4096);
            this.parentElement=nodes[parent]||null;
            this.parentNode=this.parentElement;
            this._children=[];
            this.nodeType=tag==="#text"?3:1;
            if(this.parentElement) this.parentElement._children.push(this);
            this.localName=tag; this.tagName=tag.toUpperCase(); this.nodeName=this.tagName;
            this._lang=lang;this._dir=dir;
            this._id=id;this._class=cls;this._text=text;this._src=src;this._hidden=!!hidden;
            this._value=value; this.title=title;this._href=href;this._poster="";
            this._muted=false;this._volume=.8;this._time=0;this._speed=1;
            this.paused=true;this.ended=false;this.duration=NaN;
            this.currentSrc="";this.videoWidth=0;this.videoHeight=0;
            this._frames=0;this._dropped=0;this.readyState=0;this.error=null;
            this.classList=classes(this);
            const properties=Object.create(null);
            for(const part of style.split(";")) {
                const pos=part.indexOf(":");
                if (pos>0) properties[part.slice(0,pos).trim()]=part.slice(pos+1).trim();
            }
            const css=()=>Object.entries(properties).map(([k,v])=>k+":"+v).join(";");
            const key=k=>String(k).startsWith("--")?String(k):String(k).replace(/[A-Z]/g,c=>"-"+c.toLowerCase());
            const set=(k,v)=>{
                if(k==="cssText") {
                    for(const old of Object.keys(properties)) delete properties[old];
                    for(const part of String(v).split(";")) {
                        const pos=part.indexOf(":");
                        if(pos>0) properties[part.slice(0,pos).trim()]=part.slice(pos+1).trim();
                    }
                } else properties[key(k)]=String(v);
                emit(STYLE,index,css());return true;
            };
            this.style=new Proxy(properties,{
                set:(obj,k,v)=>set(k,v),
                get:(obj,k)=>k==="setProperty"?set:k==="cssText"?css():properties[key(k)]||""
            });
            listeners(this,index);
            queries(this,()=>elements(this));
            for(const name of ["click","timeupdate","play","pause","ended","loadedmetadata","change",
                               "loadeddata","error","volumechange","waiting","playing","ratechange"]) {
                let fn=null;
                Object.defineProperty(this,"on"+name,{
                    get:()=>fn,set:f=>{fn=f;if(typeof f==="function") emit(LISTEN,index,name);}
                });
            }
            if(clickHandler) {
                try {this.onclick=new Function("event",clickHandler);}
                catch(_) {}
            }
        }
        getContext(name) {
            if(this.localName!=="canvas" || name!=="2d") return null;
            if(!this._ctx) this._ctx=new Context2D(this);
            return this._ctx;
        }
        _sizeChanged() {
            if(this.localName!=="canvas") return;
            this._ctx?._reset();
            emit(CANVAS,this._idx,"D "+this._width+" "+this._height);
        }
        get width() {return this._width;}
        get height() {return this._height;}
        set width(v) {this._width=Math.trunc(clamp(v,1,4096));this._sizeChanged();}
        set height(v) {this._height=Math.trunc(clamp(v,1,4096));this._sizeChanged();}
        get id() {return this._id;}
        set id(v) {this._id=String(v);emit(ID,this._idx,this._id);}
        get href() {return this._href;}
        set href(v) {this._href=String(v);emit(HREF,this._idx,this._href);}
        get lang() {return this._lang;}
        set lang(v) {this._lang=String(v);emit(LANG,this._idx,this._lang);}
        get dir() {return this._dir;}
        set dir(v) {this._dir=String(v);emit(DIR,this._idx,this._dir);}
        get children() {return this._children.filter(c=>c.nodeType===1);}
        get childNodes() {return this._children.slice();}
        get childElementCount() {return this.children.length;}
        get firstChild() {return this._children[0]||null;}
        get lastChild() {return this._children.at(-1)||null;}
        get nextSibling() {
            const items=this.parentNode?._children;
            return items?items[items.indexOf(this)+1]??null:null;
        }
        get nextElementSibling() {
            let el=this.nextSibling;
            while(el && el.nodeType!==1) el=el.nextSibling;
            return el;
        }
        _detach() {
            if(this.parentNode) {
                const items=this.parentNode._children;
                const at=items.indexOf(this);
                if(at>=0) items.splice(at,1);
            }
            this.parentNode=this.parentElement=null;
        }
        remove() {if(this.parentNode && emit(REMOVE,this._idx,"")) this._detach();}
        removeChild(c) {if(c?.parentNode===this) c.remove();return c;}
        replaceChildren(...nodes) {this.textContent="";this.append(...nodes);}
        replaceWith(...nodes) {this.before(...nodes);this.remove();}
        insertBefore(c,before) {return insert(this,c,before);}
        appendChild(c) {return insert(this,c,null);}
        append(...xs) {for(const x of xs) insert(this,x,null);}
        prepend(...xs) {const p=this.firstChild;for(const x of xs) insert(this,x,p);}
        before(...xs) {if(this.parentNode) for(const x of xs) insert(this.parentNode,x,this);}
        after(...xs) {
            const next=this.nextSibling;
            if(this.parentNode) for(const x of xs) insert(this.parentNode,x,next);
        }
        set innerHTML(html) {this.textContent="";adjacent(this,"beforeend",html);}
        insertAdjacentHTML(position,html) {adjacent(this,String(position).toLowerCase(),html);}
        get firstElementChild() {return this.children[0]??null;}
        get lastElementChild() {return this.children.at(-1)??null;}
        get textContent() {return this._text+this._children.map(c=>c.textContent).join("");}
        set textContent(v) {
            const text=String(v??"");
            if(!emit(TEXT,this._idx,text)) return;
            this._text=text;
            for(const child of this._children) child.parentNode=child.parentElement=null;
            this._children.length=0;
        }
        get innerText() {return this.textContent;}
        set innerText(v) {this.textContent=v;}
        get className() {return this._class;}
        set className(v) {this._class=String(v);emit(CLS,this._idx,this._class);}
        get hidden() {return this._hidden;}
        set hidden(v) {this._hidden=!!v;emit(HIDDEN,this._idx,v?"1":"0");}
        get src() {return this._src;}
        set src(v) {this._src=String(v);emit(SRC,this._idx,this._src);}
        get poster() {return this._poster;}
        set poster(v) {this._poster=String(v);emit(POSTER,this._idx,this._poster);}
        get value() {return this._value;}
        set value(v) {this._value=String(v);emit(VALUE,this._idx,this._value);}
        get currentTime() {return this._time;}
        set currentTime(v) {this._time=clamp(v,0,1000000);emit(SEEK,this._idx,Math.round(this._time*1000));}
        get playbackRate() {return this._speed;}
        set playbackRate(v) {
            const value=Number(v);
            if(!Number.isFinite(value) || value<=0) return;
            this._speed=Math.round(clamp(value,.5,2)*4)/4;
            emit(RATE,this._idx,Math.round(this._speed*100));
        }
        get volume() {return this._volume;}
        set volume(v) {this._volume=clamp(v,0,1);emit(VOLUME,this._idx,Math.round(this._volume*100));}
        get muted() {return this._muted;}
        set muted(v) {this._muted=!!v;emit(MUTE,this._idx,v?"1":"0");}
        play() {this.paused=false;this.ended=false;emit(PLAY,this._idx,"");return Promise.resolve();}
        pause() {this.paused=true;emit(PAUSE,this._idx,"");}
        load() {}
        canPlayType(s) {
            const mime=String(s).split(";")[0].trim().toLowerCase();
            return /^(?:(?:audio|video)\/(?:mp4|webm|ogg|mpeg|x-matroska)|video\/(?:mp2t|quicktime|x-msvideo)|audio\/(?:wav|x-wav|aac|flac|opus|mpegurl)|application\/(?:ogg|dash\+xml|vnd\.apple\.mpegurl|x-mpegurl))$/.test(mime)?"maybe":"";
        }
        getVideoPlaybackQuality() {
            return {creationTime:now,totalVideoFrames:this._frames,droppedVideoFrames:this._dropped};
        }
        setAttribute(k,v) {
            if (k==="class") this.className=v;
            else if(k==="hidden") this.hidden=true;
            else if(k==="style") this.style.cssText=v;
            else if(["src","poster","value","muted","id","href","lang","dir","width","height"].includes(k)) this[k]=v;
        }
        getAttribute(k) {return k==="class"?this.className:this[k]??null;}
        removeAttribute(k) {if (k==="hidden") this.hidden=false;}
        matches(selector) {return matches(this,selector);}
        click() {this.dispatchEvent({type:"click"});}
    }
    for(const row of seed.nodes) {
        const el=new Element(nodes.length,row);
        nodes.push(el);
    }
    let title=seed.title;
    for (const [k,v] of Object.entries({HAVE_NOTHING:0,HAVE_METADATA:1,HAVE_CURRENT_DATA:2,
                                           HAVE_FUTURE_DATA:3,HAVE_ENOUGH_DATA:4})) {
        Object.defineProperty(Element,k,{value:v});
        Object.defineProperty(Element.prototype,k,{value:v});
    }
    const location=Object.freeze({href:seed.url,toString(){return seed.url;}});
    const document={
        readyState:"loading",location,URL:seed.url,
        getElementById:id=>elements(nodes[0]).find(e=>e.id===String(id))??null,
        createElement:create,
        createTextNode(text){const el=create("#text");el.textContent=text;return el;},
        get title(){return title;},
        set title(v){title=String(v);emit(TITLE,0,title);}
    };
    queries(document,()=>elements(nodes[0]));
    document.documentElement=document.querySelector("html")||nodes[0];
    document.body=document.querySelector("body")||nodes[0];
    listeners(document,0);
    listeners(globalThis,0);
    function timer(fn,delay,repeat,args) {
        if(typeof fn!=="function" || timers.size>=24) return 0;
        delay=clamp(delay,20,60000);
        const id=nextTimer++;
        timers.set(id,{fn,deadline:now+delay,repeat:repeat?delay:0,args});
        return id;
    }
    const pending=new Map();
    let sequence=0;
    function fetch(input,options={}) {
        return new Promise((resolve,reject)=>{
            const url=String(input);
            if(String(options.method||"GET").toUpperCase()!=="GET" || options.body!=null ||
               options.headers!=null || options.credentials==="include" || pending.size>=4 ||
               sequence>=32 || options.signal?.aborted) {
                reject(new TypeError("Only bounded same-origin GET requests are available"));
                return;
            }
            const id=sequence++;
            if(!emit(FETCH,id,url)) {reject(new TypeError("Request unavailable"));return;}
            pending.set(id,{resolve,reject});
        });
    }
    class Response {
        constructor(body="",init={}) {
            this.status=init.status??200;
            this.url=init.url||"";
            this.ok=this.status>=200 && this.status<=299;
            this.bodyUsed=false;
            this._body=String(body);
        }
        async text() {
            if(this.bodyUsed)throw new TypeError("Response already read");
            this.bodyUsed=true;
            return this._body;
        }
        async json() {return JSON.parse(await this.text());}
        clone() {
            if(this.bodyUsed)throw new TypeError("Response already read");
            return new Response(this._body,this);
        }
    }
    Object.assign(globalThis,{
        fetch,Response,document,Element,HTMLElement:Element,HTMLMediaElement:Element,location,
        CanvasRenderingContext2D:Context2D,
        requestAnimationFrame:fn=>timer(()=>fn(now),20,false,[]),
        cancelAnimationFrame:id=>timers.delete(id),
        performance:Object.freeze({now:()=>now}),
        Audio:function(src) {const n=create("audio");if(src)n.src=src;return n;},
        Image:function() {return create("img");},
        window:globalThis,self:globalThis,innerWidth:seed.width,innerHeight:seed.height,
        navigator:Object.freeze({userAgent:"HMH-Wave/0.3",language:seed.chinese?"zh-CN":"en-US",
            languages:Object.freeze(seed.chinese?["zh-CN","zh","en"]:["en-US","en"])}),
        console:{log(){},info(){},warn(){},error(){}},
        setTimeout:(fn,delay,...args)=>timer(fn,delay,false,args),
        setInterval:(fn,delay,...args)=>timer(fn,delay,true,args),
        clearInterval:id=>timers.delete(id),clearTimeout:id=>timers.delete(id)
    });
    return function dispatch(type,target,index,time,duration,paused,volume,stamp,value,status,body,url,
                             mediaWidth,mediaHeight,frames,drops,readyState,ended,failed,source,speed) {
        now=stamp;
        const player=nodes[index];
        if(player) {
            player._time=time/1000;
            player.duration=duration/1000;
            player.paused=!!paused;player.ended=!!ended;
            player.videoWidth=mediaWidth;player.videoHeight=mediaHeight;
            player.readyState=readyState;player.currentSrc=source;
            player._frames=frames;player._dropped=drops;
            player.error=failed?{code:4,message:"Media unavailable"}:null;
            player._speed=speed>0?speed/100:1;
            player._volume=volume/100;player._muted=!volume;
        }
        if(type==="ready") {
            document.readyState="interactive";
            document.dispatchEvent({type:"DOMContentLoaded"});
            globalThis.dispatchEvent({type:"DOMContentLoaded"});
            document.readyState="complete";
            globalThis.dispatchEvent({type:"load"});
        } else if(type==="fetch") {
            const request=pending.get(target);
            if(request) {
                pending.delete(target);
                if(status) request.resolve(new Response(body,{status,url}));
                else request.reject(new TypeError("Request failed or blocked by Wave"));
            }
        } else if(type==="timer") {
            for(const [id,t] of [...timers]) if(t.deadline<=now) {
                if(!t.repeat) timers.delete(id); else t.deadline=now+t.repeat;
                t.fn(...t.args);
            }
        } else if(nodes[target]) {
            if(type==="change")nodes[target]._value=value;
            nodes[target].dispatchEvent({type});
        }
        let due=Infinity;
        for(const t of timers.values()) due=Math.min(due,t.deadline);
        return Number.isFinite(due)?Math.max(1,Math.ceil(due-now)):0;
    };
})
