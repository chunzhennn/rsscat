{{/*
Expand the name of the chart.
*/}}
{{- define "rsscat.name" -}}
{{- default .Chart.Name .Values.nameOverride | trunc 63 | trimSuffix "-" }}
{{- end }}

{{/*
Create a default fully qualified app name.
*/}}
{{- define "rsscat.fullname" -}}
{{- if .Values.fullnameOverride }}
{{- .Values.fullnameOverride | trunc 63 | trimSuffix "-" }}
{{- else }}
{{- $name := default .Chart.Name .Values.nameOverride }}
{{- if contains $name .Release.Name }}
{{- .Release.Name | trunc 63 | trimSuffix "-" }}
{{- else }}
{{- printf "%s-%s" .Release.Name $name | trunc 63 | trimSuffix "-" }}
{{- end }}
{{- end }}
{{- end }}

{{/*
Create chart name and version as used by the chart label.
*/}}
{{- define "rsscat.chart" -}}
{{- printf "%s-%s" .Chart.Name .Chart.Version | replace "+" "_" | trunc 63 | trimSuffix "-" }}
{{- end }}

{{/*
Common labels
*/}}
{{- define "rsscat.labels" -}}
helm.sh/chart: {{ include "rsscat.chart" . }}
{{ include "rsscat.selectorLabels" . }}
{{- if .Chart.AppVersion }}
app.kubernetes.io/version: {{ .Chart.AppVersion | quote }}
{{- end }}
app.kubernetes.io/managed-by: {{ .Release.Service }}
{{- end }}

{{/*
Selector labels
*/}}
{{- define "rsscat.selectorLabels" -}}
app.kubernetes.io/name: {{ include "rsscat.name" . }}
app.kubernetes.io/instance: {{ .Release.Name }}
{{- end }}

{{/*
Create the name of the service account to use
*/}}
{{- define "rsscat.serviceAccountName" -}}
{{- if .Values.serviceAccount.create }}
{{- default (include "rsscat.fullname" .) .Values.serviceAccount.name }}
{{- else }}
{{- default "default" .Values.serviceAccount.name }}
{{- end }}
{{- end }}

{{/*
Secret name to reference for environment variables
*/}}
{{- define "rsscat.secretName" -}}
{{- if .Values.secrets.existingSecret }}
{{- .Values.secrets.existingSecret }}
{{- else }}
{{- printf "%s-secrets" (include "rsscat.fullname" .) }}
{{- end }}
{{- end }}

{{/*
PersistentVolumeClaim name
*/}}
{{- define "rsscat.pvcName" -}}
{{- if .Values.persistence.existingClaim }}
{{- .Values.persistence.existingClaim }}
{{- else }}
{{- printf "%s-data" (include "rsscat.fullname" .) }}
{{- end }}
{{- end }}

{{/*
Format a list of strings as a TOML string array
*/}}
{{- define "rsscat.tomlStringArray" -}}
[{{- range $i, $v := . }}{{- if $i }}, {{ end }}{{ $v | quote }}{{- end }}]
{{- end }}
