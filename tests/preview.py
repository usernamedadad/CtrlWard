from PIL import Image,ImageDraw,ImageFont
from pathlib import Path
import numpy as np,wave,subprocess,imageio_ffmpeg
W,H=1152,648
y,x=np.mgrid[:H,:W]
r=np.hypot(x-W*.5,(y-H*.52)*1.4)
fog=np.exp(-(r/410)**2)
wavefield=np.sin(x*.008+y*.0019)+np.cos(y*.013)+.34*np.sin(.009*x-.017*y)+.11*np.cos(.018*x+.013*y)
lines=np.clip((np.cos(wavefield*34)-.948)*21,0,1)*(1-.94*fog)
base=np.stack([13+fog*9+lines*12,22+fog*26+lines*23,27+fog*24+lines*20],2)
base+=np.random.default_rng(12).normal(0,1,(H,W,1))
base=Image.fromarray(base.clip(0,255).astype('uint8'))
def font(size,bold=False):return ImageFont.truetype('C:/Windows/Fonts/msyh'+('bd' if bold else '')+'.ttc',size)
ff=imageio_ffmpeg.get_ffmpeg_exe()
Path('dist').mkdir(exist_ok=True)
path='dist/CtrlWard-Cast.mp4'
samples=np.zeros(44100*11,dtype='<i2')
for i,key in enumerate(['green','red']):
 with wave.open('bin/'+key+'.wav') as w:
  data=np.frombuffer(w.readframes(w.getnframes()),'<i2')
  start=i*44100*3+14700;samples[start:start+len(data)]=data
for at in (6,7,8):
 samples[44100*at:44100*at+len(data)]=data
with wave.open('bin/preview.wav','wb') as w:
 w.setparams((1,2,44100,0,'NONE',''));w.writeframes(samples.tobytes())
proc=subprocess.Popen([ff,'-v','error','-y','-f','rawvideo','-pix_fmt','rgb24','-s',f'{W}x{H}','-r','30','-i','-','-i','bin/preview.wav','-c:v','libx264','-crf','16','-pix_fmt','yuv420p','-c:a','aac','-movflags','+faststart',path],stdin=subprocess.PIPE)
still=Image.new('RGB',(960,380))
for i,key in enumerate(['green','red']):
 raw=np.memmap('bin/'+key+'.raw',dtype='uint8',mode='r',shape=(78,640,640,4))
 bg=base.copy();d=ImageDraw.Draw(bg)
 col=['#96f8cb','#ff9983'][i]
 d.text((43,33),'CtrlWard',font=font(18,True),fill='#d5e4d9')
 d.text((W-44,34),['01   /   假眼','02   /   真眼'][i],anchor='ra',font=font(18),fill=col)
 d.text((W//2,523),['瞬发插眼','单目标真眼'][i],font=font(24,True),fill='#edf7ef',anchor='mm')
 d.text((W//2,563),['Ctrl  +  Alt  +  W','Ctrl  +  Alt  +  G'][i],font=font(18),fill=col,anchor='mm')
 d.line((43,82,W-43,82),fill='#28403f')
 for j in range(90):
  k=j-10
  fr=bg.copy()
  if 0<=k<78:
   a=Image.fromarray(raw[k][:,:,[2,1,0,3]],'RGBa').convert('RGBA')
   a.putalpha(a.getchannel('A').point(lambda u: int(u*.95*max(0,min(1,(2.32-k/30)/.55)))))
   fr.paste(a,(W//2-320,-38),a)
  if k==23:
   still.paste(fr.crop((336,119,816,499)),(480*i,0))
  proc.stdin.write(fr.tobytes())
bars=np.memmap('bin/strip.raw',dtype='uint8',mode='r',shape=(4,144,1480,4))
for j in range(150):
 i=min(j//30,3)
 bg=base.copy();d=ImageDraw.Draw(bg)
 d.text((43,33),'CtrlWard',font=font(18,True),fill='#d5e4d9')
 d.text((W-44,34),'03   /   真眼多选',anchor='ra',font=font(18),fill='#ff9983')
 d.line((43,82,W-43,82),fill='#28403f')
 bar=Image.fromarray(bars[i][:,:,[2,1,0,3]],'RGBa').convert('RGBA').resize((1110,108),Image.Resampling.LANCZOS)
 bg.paste(bar,(21,390),bar)
 d.text((W//2,563),'多选条离屏演示    /    示例数据',font=font(15),fill='#a5b6b6',anchor='mm')
 label=['长按 Ctrl + Alt + G，记下第一处','切到另一个标签页，再按一次','继续追加，点掉不需要的目标','确认插眼，保存为一颗真眼'][i]
 d.text((W//2,150),label,font=font(27,True),fill='#fff2d8',anchor='mm')
 if i<3:
  sprite=Image.fromarray(raw[j%30][:,:,[2,1,0,3]],'RGBa').convert('RGBA').resize((320,320),Image.Resampling.LANCZOS)
  bg.paste(sprite,(80+322*i,106),sprite)
 else:d.text((W//2,266),'2 个目标   ·   永久',anchor='mm',font=font(22),fill='#ffbc98')
 proc.stdin.write(bg.tobytes())
bg.save('dist/CtrlWard-Targets.png')
proc.stdin.close();assert proc.wait()==0
still.save('dist/CtrlWard-Cast.png')
