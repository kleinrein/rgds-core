#!/system/bin/sh
# inside Android: turn off what a game does not need, install and open an APK full screen
export PATH=/system/bin
for p in $(pm list packages | sed 's/package://' | grep -E 'phone$|bluetooth|deskclock|calendar|contacts|dialer|gallery|email|music|printspooler|traceur|wallpaper|dreams|camera2|messaging|quicksearch|launcher3|egg|stk|managedprovisioning|cellbroadcast|ims|companiondevice|bips|simappdialog|soundpicker|statementservice|musicfx|html|onetimeinit'); do pm disable-user --user 0 $p > /dev/null 2>&1; done
settings put global window_animation_scale 0; settings put global transition_animation_scale 0; settings put global policy_control immersive.full='*'
cp /data/apks/*.apk /data/local/tmp/ 
for a in /data/local/tmp/*.apk; do s=$(date +%s%N); pm install -r $a; echo "$a install $((($(date +%s%N)-s)/1000000)) ms"; done
pm list packages -3
