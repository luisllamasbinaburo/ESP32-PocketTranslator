# Copy to config/local.ps1 (ignored by git) and fill in. tools/start.ps1 loads it.
$env:TRANSLATOR_TOKEN = 'change-this-example-token-123456'   # same as DEVICE_TOKEN in secrets.h
$env:OPENAI_API_KEY = ''
$env:TRANSLATOR_DEMO = 'false'
# Optional
# $env:TRANSLATOR_STT_MODEL = 'gpt-transcribe'
# $env:TRANSLATOR_TEXT_MODEL = 'gpt-4.1-mini'
# $env:TRANSLATOR_TTS_MODEL = 'gpt-4o-mini-tts'
# $env:TRANSLATOR_TTS_VOICE = 'alloy'
# $env:TRANSLATOR_DISCOVERY_PORT = '5059'
# $env:ASPNETCORE_URLS = 'http://0.0.0.0:5059'
