@echo off
cd /d "%~dp0.."
echo Deploying website/ to Cloudflare Pages (project: nevo)...
call npx.cmd --yes wrangler@3 pages deploy website --project-name=nevo --branch=main --commit-dirty=true
pause
